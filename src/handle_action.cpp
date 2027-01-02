#include "modern_throw.h"
#include "modern_reach.h"
#include "game.h" // IWYU pragma: associated
#if defined(ENABLE_FP3D)
#include "cata_scope_helpers.h"
#include "fp3d_compositor.h"
#include "modern_2d_camera.h"
#include "fp3d_walk_redraw.h"
#include "fp3d_construction.h"
#include "fp3d_door_activity.h"
#include "fp3d_input.h"
#include "fp3d_interaction.h"
#include "realtime_collision.h"
#include "fp3d_panel_input.h"
#include "fp3d_melee_activity.h"
#include "fp3d_reach.h"
#if defined(TILES)
#include "cata_imgui.h"
#include "fp3d_hud.h"
#include "fp3d_quick_menu.h"
#include "fp3d_vehicle_panel.h"
#include "fp3d_vehicle_status.h"
#include "realtime_vehicle.h"
#include "fp3d_simple_ui.h"
#endif
#include "fp3d_inventory.h"
#include "fp3d_reload_wheel.h"
#include "fp3d_modern_ui.h"
#include "fp3d_regression.h"
#include "iexamine.h"
#include "input.h"
#include "talker.h"
#include "veh_utils.h"
#endif

#include <chrono>
#include <cmath>
#include <initializer_list>
#include <list>
#include <map>
#include <sstream>
#include <string>
#include <utility>

#include "action.h"
#include "activity_actor_definitions.h"
#include "advanced_inv.h"
#include "auto_note.h"
#include "auto_pickup.h"
#include "avatar.h"
#include "avatar_action.h"
#include "bionics.h"
#include "bodygraph.h"
#include "bodypart.h"
#include "cached_options.h"
#include "calendar.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "character.h"
#include "character_attire.h"
#include "character_martial_arts.h"
#include "clzones.h"
#include "color.h"
#include "construction.h"
#include "creature_tracker.h"
#include "fp3d_ui_language.h"
#include "realtime_bash.h"
#include "realtime_spell_cast.h"
#include "realtime_modal_input.h"
#include "realtime_reading.h"
#include "realtime_wait.h"
#include "cursesdef.h"
#include "damage.h"
#include "debug.h"
#include "debug_menu.h"
#include "diary.h"
#include "distraction_manager.h"
#include "do_turn.h"
#include "event.h"
#include "event_bus.h"
#include "faction.h"
#include "field.h"
#include "field_type.h"
#include "flag.h"
#include "game_constants.h"
#include "game_inventory.h"
#include "gamemode.h"
#include "gates.h"
#include "gun_mode.h"
#include "help.h"
#include "input_context.h"
#include "input_enums.h"
#include "inventory_ui.h"
#include "item.h"
#include "item_group.h"
#include "line.h"
#include "itype.h"
#include "iuse.h"
#include "level_cache.h"
#include "magic.h"
#include "magic_enchantment.h"
#include "magic_type.h"
#include "make_static.h"
#include "map.h"
#include "map_iterator.h"
#include "mapdata.h"
#include "mapsharing.h"
#include "math_parser_diag_value.h"
#include "mdarray.h"
#include "messages.h"
#include "monster.h"
#include "move_mode.h"
#include "mtype.h"
#include "mutation.h"
#include "options.h"
#include "output.h"
#include "overmap_ui.h"
#include "panels.h"
#include "pathfinding.h"
#include "player_activity.h"
#include "point.h"
#include "popup.h"
#include "ranged.h"
#include "rng.h"
#include "safemode_ui.h"
#include "sleep.h"
#include "sounds.h"
#include "string_formatter.h"
#include "string_input_popup.h"
#include "timed_event.h"
#include "translation.h"
#include "translations.h"
#include "ui_manager.h"
#include "uilist.h"
#include "uistate.h"
#include "units.h"
#include "value_ptr.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "vpart_range.h"
#include "weather.h"
#include "weather_type.h"
#include "worldfactory.h"

enum class direction : unsigned int;

#if defined(TILES)
#include "cata_tiles.h" // all animation functions will be pushed out to a cata_tiles function in some manner
#include "sdltiles.h"
#endif

static const activity_id ACT_FERTILIZE_PLOT( "ACT_FERTILIZE_PLOT" );
static const activity_id ACT_MOVE_LOOT( "ACT_MOVE_LOOT" );
static const activity_id ACT_MULTIPLE_BUTCHER( "ACT_MULTIPLE_BUTCHER" );
static const activity_id ACT_MULTIPLE_CHOP_PLANKS( "ACT_MULTIPLE_CHOP_PLANKS" );
static const activity_id ACT_MULTIPLE_CHOP_TREES( "ACT_MULTIPLE_CHOP_TREES" );
static const activity_id ACT_MULTIPLE_CONSTRUCTION( "ACT_MULTIPLE_CONSTRUCTION" );
static const activity_id ACT_MULTIPLE_DIS( "ACT_MULTIPLE_DIS" );
static const activity_id ACT_MULTIPLE_FARM( "ACT_MULTIPLE_FARM" );
static const activity_id ACT_MULTIPLE_MINE( "ACT_MULTIPLE_MINE" );
static const activity_id ACT_MULTIPLE_MOP( "ACT_MULTIPLE_MOP" );
static const activity_id ACT_SPELLCASTING( "ACT_SPELLCASTING" );
static const activity_id ACT_VEHICLE_DECONSTRUCTION( "ACT_VEHICLE_DECONSTRUCTION" );
static const activity_id ACT_VEHICLE_REPAIR( "ACT_VEHICLE_REPAIR" );
static const activity_id ACT_WAIT( "ACT_WAIT" );
static const activity_id ACT_WAIT_STAMINA( "ACT_WAIT_STAMINA" );
static const activity_id ACT_WAIT_WEATHER( "ACT_WAIT_WEATHER" );

static const bionic_id bio_remote( "bio_remote" );

static const damage_type_id damage_cut( "cut" );

static const efftype_id effect_alarm_clock( "alarm_clock" );
static const efftype_id effect_incorporeal( "incorporeal" );
static const efftype_id effect_laserlocked( "laserlocked" );
static const efftype_id effect_stunned( "stunned" );

static const flag_id json_flag_ALLOWS_REMOTE_USE( "ALLOWS_REMOTE_USE" );
static const flag_id json_flag_MOP( "MOP" );
static const flag_id json_flag_NO_UNLOAD( "NO_UNLOAD" );

static const gun_mode_id gun_mode_AUTO( "AUTO" );
static const gun_mode_id gun_mode_BURST( "BURST" );

static const itype_id fuel_type_animal( "animal" );
static const itype_id itype_radiocontrol( "radiocontrol" );

static const json_character_flag json_flag_ALARMCLOCK( "ALARMCLOCK" );
static const json_character_flag json_flag_CANNOT_ATTACK( "CANNOT_ATTACK" );
static const json_character_flag json_flag_LEVITATION( "LEVITATION" );
static const json_character_flag json_flag_SUBTLE_SPELL( "SUBTLE_SPELL" );

static const material_id material_glass( "glass" );

static const quality_id qual_CUT( "CUT" );

static const skill_id skill_melee( "melee" );

static const trait_id trait_BRAWLER( "BRAWLER" );
static const trait_id trait_GUNSHY( "GUNSHY" );
static const trait_id trait_HIBERNATE( "HIBERNATE" );
static const trait_id trait_PROF_CHURL( "PROF_CHURL" );
static const trait_id trait_SHELL2( "SHELL2" );
static const trait_id trait_SHELL3( "SHELL3" );
static const trait_id trait_WAYFARER( "WAYFARER" );

static const zone_type_id zone_type_CHOP_TREES( "CHOP_TREES" );
static const zone_type_id zone_type_CONSTRUCTION_BLUEPRINT( "CONSTRUCTION_BLUEPRINT" );
static const zone_type_id zone_type_DISASSEMBLE( "DISASSEMBLE" );
static const zone_type_id zone_type_FARM_PLOT( "FARM_PLOT" );
static const zone_type_id zone_type_LOOT_CORPSE( "LOOT_CORPSE" );
static const zone_type_id zone_type_LOOT_UNSORTED( "LOOT_UNSORTED" );
static const zone_type_id zone_type_LOOT_WOOD( "LOOT_WOOD" );
static const zone_type_id zone_type_MINING( "MINING" );
static const zone_type_id zone_type_MOPPING( "MOPPING" );
static const zone_type_id zone_type_STRIP_CORPSES( "STRIP_CORPSES" );
static const zone_type_id zone_type_UNLOAD_ALL( "UNLOAD_ALL" );
static const zone_type_id zone_type_VEHICLE_DECONSTRUCT( "VEHICLE_DECONSTRUCT" );
static const zone_type_id zone_type_VEHICLE_REPAIR( "VEHICLE_REPAIR" );

#define dbg(x) DebugLog((x),D_GAME) << __FILE__ << ":" << __LINE__ << ": "

#if defined(__ANDROID__)
extern std::map<std::string, std::list<input_event>> quick_shortcuts_map;
extern bool add_best_key_for_action_to_quick_shortcuts( action_id action,
        const std::string &category, bool back );
extern bool add_key_to_quick_shortcuts( int key, const std::string &category, bool back );
#endif

static bool has_vehicle_control( avatar &player_character );

class user_turn
{

    private:
        std::chrono::time_point<std::chrono::steady_clock> user_turn_start;
    public:
        user_turn() {
            user_turn_start = std::chrono::steady_clock::now();
        }

        bool has_timeout_elapsed() {
            return moves_elapsed() > 100;
        }

        int moves_elapsed() {
            const float turn_duration = get_option<float>( "TURN_DURATION" );
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - user_turn_start );
            return classic_turn_moves_elapsed( elapsed, turn_duration );
        }

        bool async_anim_timeout() {
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
            std::chrono::milliseconds elapsed_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>( now - user_turn_start );
            return elapsed_ms.count() > get_option<int>( "ANIMATION_DELAY" );
        }

        std::chrono::steady_clock::time_point last_blink_transition = std::chrono::steady_clock::now();
        bool blink_timeout() {
            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
            std::chrono::milliseconds elapsed_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>( now - last_blink_transition );
            if( elapsed_ms.count() > get_option<int>( "BLINK_SPEED" ) ) {
                last_blink_transition = now;
                return true;
            }
            return false;
        }

};

input_context game::get_player_input( std::string &action )
{
#if defined(ENABLE_FP3D)
    if( fp3d_compositor::survival_menu_available() && !u.is_dead_state() && !u.activity &&
        fp3d_modern_ui::take_resume() ) {
        action = "FP3D_PANEL";
        return get_default_mode_input_context();
    }
#endif

    map &here = get_map();

    const tripoint_bub_ms pos = u.pos_bub( here );

    input_context ctxt;
    if( uquit == QUIT_WATCH ) {
        ctxt = input_context( "DEFAULTMODE", keyboard_mode::keycode );
        ctxt.set_iso( true );
        // The list of allowed actions in death-cam mode in game::handle_action
        // *INDENT-OFF*
        for( const action_id id : {
            ACTION_TOGGLE_MAP_MEMORY,
            ACTION_CENTER,
            ACTION_SHIFT_N,
            ACTION_SHIFT_NE,
            ACTION_SHIFT_E,
            ACTION_SHIFT_SE,
            ACTION_SHIFT_S,
            ACTION_SHIFT_SW,
            ACTION_SHIFT_W,
            ACTION_SHIFT_NW,
            ACTION_LOOK,
            ACTION_KEYBINDINGS,
        } ) {
            ctxt.register_action( action_ident( id ) );
        }
        // *INDENT-ON*
        ctxt.register_action( "QUIT", to_translation( "Accept your fate" ) );
    } else {
        ctxt = get_default_mode_input_context();
    }

    here.update_visibility_cache( pos.z() );
    const visibility_variables &cache = here.get_visibility_variables_cache();
    const level_cache &map_cache = here.get_cache_ref( pos.z() );
    const auto &visibility_cache = map_cache.visibility_cache;
#if defined(TILES)
    // Mark cata_tiles draw caches as dirty
    tilecontext->set_draw_cache_dirty();
#endif

    user_turn current_turn;

    const auto gpu_world_owns_terrain = [&]() {
#if defined(TILES) && defined(ENABLE_FP3D)
        // Match the actual native terrain fallback, not just the selected
        // camera mode. The GPU independently animates 3D weather particles.
        const auto center = here.get_abs( u.pos_bub( here ) + u.view_offset );
        return is_draw_tiles_mode() && fp3d_compositor::world_presentation_paced() &&
               ( fp3d_compositor::covers_map( center ) || fp3d_compositor::holds_walk_texture( center ) );
#else
        return false;
#endif
    };
    const auto hud_owns_minimap = [&]( bool gpu_terrain ) {
#if defined(TILES) && defined(ENABLE_FP3D)
        return gpu_terrain && fp3d_compositor::uses_hud();
#else
        ( void )gpu_terrain;
        return false;
#endif
    };

    if( get_option<bool>( "ANIMATIONS" ) ) {
        const int TOTAL_VIEW = MAX_VIEW_DISTANCE * 2 + 1;
        point iStart( ( TERRAIN_WINDOW_WIDTH > TOTAL_VIEW ) ? ( TERRAIN_WINDOW_WIDTH - TOTAL_VIEW ) / 2 : 0,
                      ( TERRAIN_WINDOW_HEIGHT > TOTAL_VIEW ) ? ( TERRAIN_WINDOW_HEIGHT - TOTAL_VIEW ) / 2 :
                      0 );
        point iEnd( ( TERRAIN_WINDOW_WIDTH > TOTAL_VIEW ) ? TERRAIN_WINDOW_WIDTH -
                    ( TERRAIN_WINDOW_WIDTH - TOTAL_VIEW ) /
                    2 :
                    TERRAIN_WINDOW_WIDTH, ( TERRAIN_WINDOW_HEIGHT > TOTAL_VIEW ) ? TERRAIN_WINDOW_HEIGHT -
                    ( TERRAIN_WINDOW_HEIGHT - TOTAL_VIEW ) /
                    2 : TERRAIN_WINDOW_HEIGHT );

        if( fullscreen ) {
            iStart.x = 0;
            iStart.y = 0;
            iEnd.x = TERMX;
            iEnd.y = TERMY;
        }

        //x% of the Viewport, only shown on visible areas
        const weather_animation_t weather_info = weather.weather_id->weather_animation;
        point offset( u.view_offset.xy().raw() + point( -getmaxx( w_terrain ) / 2 + pos.x(),
                      -getmaxy( w_terrain ) / 2 + pos.y() ) );

#if defined(TILES)
        if( g->is_tileset_isometric() ) {
            iStart.x = 0;
            iStart.y = 0;
            iEnd.x = MAPSIZE_X;
            iEnd.y = MAPSIZE_Y;
            offset.x = 0;
            offset.y = 0;
        }
#endif //TILES

        // TODO: Move the weather calculations out of here.
        const bool bWeatherEffect = weather_info.symbol != NULL_UNICODE;
        const int dropCount = static_cast<int>( iEnd.x * iEnd.y * weather_info.factor );

        weather_printable wPrint;
        wPrint.colGlyph = weather_info.color;
        wPrint.cGlyph = weather_info.symbol;
        wPrint.wtype = weather.weather_id;
        wPrint.vdrops.clear();

        ctxt.set_timeout( 125 );

        shared_ptr_fast<game::draw_callback_t> animation_cb =
        make_shared_fast<game::draw_callback_t>( [&]() {
            if( !gpu_world_owns_terrain() ) {
                draw_weather( wPrint );
            }

            if( uquit != QUIT_WATCH ) {
                draw_sct();
            }
        } );
        add_draw_callback( animation_cb );

        creature_tracker &creatures = get_creature_tracker();
        do {
            const bool gpu_terrain = gpu_world_owns_terrain();
            if( !gpu_terrain && bWeatherEffect && get_option<bool>( "ANIMATION_RAIN" ) ) {
                /*
                Location to add rain drop animation bits! Since it refreshes w_terrain it can be added to the animation section easily
                Get tile information from above's weather information:
                WEATHER_DRIZZLE | WEATHER_LIGHT_DRIZZLE | WEATHER_RAINY | WEATHER_RAINSTORM | WEATHER_THUNDER | WEATHER_LIGHTNING = "weather_rain_drop"
                WEATHER_FLURRIES | WEATHER_SNOW | WEATHER_SNOWSTORM = "weather_snowflake"
                */
                invalidate_main_ui_adaptor();

                wPrint.vdrops.clear();

                for( int i = 0; i < dropCount; i++ ) {
                    const point iRand( rng( iStart.x, iEnd.x - 1 ), rng( iStart.y, iEnd.y - 1 ) );
                    const point map( iRand + offset );

                    const tripoint_bub_ms mapp( map.x, map.y, pos.z() );

                    if( here.inbounds( mapp ) && here.is_outside( mapp ) &&
                        here.get_visibility( visibility_cache[mapp.x()][mapp.y()], cache ) ==
                        visibility_type::CLEAR &&
                        !creatures.creature_at( mapp, true ) ) {
                        // Suppress if a critter is there
                        wPrint.vdrops.emplace_back( iRand.x, iRand.y );
                    }
                }
            }
            // don't bother calculating SCT if we won't show it
            if( uquit != QUIT_WATCH && get_option<bool>( "ANIMATION_SCT" ) && !SCT.vSCT.empty() ) {
                invalidate_main_ui_adaptor();

                SCT.advanceAllSteps();

                //Check for creatures on all drawing positions and offset if necessary
                for( auto iter = SCT.vSCT.rbegin(); iter != SCT.vSCT.rend(); ++iter ) {
                    const direction oCurDir = iter->getDirection();
                    const int width = utf8_width( iter->getText() );
                    for( int i = 0; i < width; ++i ) {
                        tripoint_bub_ms tmp( iter->getPosX() + i, iter->getPosY(), here.get_abs_sub().z() );
                        const Creature *critter = creatures.creature_at( tmp, true );

                        if( critter != nullptr && u.sees( here, *critter ) ) {
                            i = -1;
                            int iPos = iter->getStep() + iter->getStepOffset();
                            for( auto iter2 = iter; iter2 != SCT.vSCT.rend(); ++iter2 ) {
                                if( iter2->getDirection() == oCurDir &&
                                    iter2->getStep() + iter2->getStepOffset() <= iPos ) {
                                    if( iter2->getType() == "hp" ) {
                                        iter2->advanceStepOffset();
                                    }

                                    iter2->advanceStepOffset();
                                    iPos = iter2->getStep() + iter2->getStepOffset();
                                }
                            }
                        }
                    }
                }
            }

            if( pixel_minimap_option && !hud_owns_minimap( gpu_terrain ) ) {
                // The classic minimap still needs its native redraw. With the
                // live 3D HUD, the minimap is drawn during presentation.
                invalidate_main_ui_adaptor();
            }

            std::unique_ptr<static_popup> deathcam_msg_popup;
            if( uquit == QUIT_WATCH ) {
                deathcam_msg_popup = std::make_unique<static_popup>();
                deathcam_msg_popup
                ->wait_message( c_red, _( "Press %s to accept your fate…" ), ctxt.get_desc( "QUIT" ) )
                .on_top( true );
            }

            // Remove asynchronous animations after animation delay if no input
            if( current_turn.async_anim_timeout() ) {
                g->void_async_anim_curses();
#if defined(TILES)
                tilecontext->void_async_anim();
#else
                // Curses does not redraw itself so do it here
                g->invalidate_main_ui_adaptor();
#endif
            }

            if( g->has_blink_curses() && current_turn.blink_timeout() ) {
                // Toggle blink phase and redraw
                g->blink_active_phase = !g->blink_active_phase;
                g->invalidate_main_ui_adaptor();
            }

            ui_manager::redraw_invalidated();
        } while( handle_mouseview( ctxt, action ) && uquit != QUIT_WATCH
                 && ( action != "TIMEOUT" || !current_turn.has_timeout_elapsed() ) );
        ctxt.reset_timeout();
    } else {
        ctxt.set_timeout( 125 );
        while( handle_mouseview( ctxt, action ) ) {
            if( action == "TIMEOUT" && current_turn.has_timeout_elapsed() ) {
                break;
            }
        }
        ctxt.reset_timeout();
    }

    return ctxt;
}

static void rcdrive( const point_rel_ms &d )
{
    Character &player_character = get_player_character();
    map &here = get_map();
    diag_value const *car_location = player_character.maybe_get_value( "remote_controlling" );

    if( !car_location ) {
        //no turned radio car found
        add_msg( m_warning, _( "No radio car connected." ) );
        return;
    }
    // FIXME: migrate to abs
    tripoint_bub_ms c{ car_location->tripoint().raw() };

    auto rc_pairs = here.get_rc_items( c );
    auto rc_pair = rc_pairs.begin();
    for( ; rc_pair != rc_pairs.end(); ++rc_pair ) {
        if( rc_pair->second->has_flag( flag_RADIOCAR ) && rc_pair->second->active ) {
            break;
        }
    }
    if( rc_pair == rc_pairs.end() ) {
        add_msg( m_warning, _( "No radio car connected." ) );
        player_character.remove_value( "remote_controlling" );
        return;
    }
    item *rc_car = rc_pair->second;

    tripoint_bub_ms dest( c + d );
    if( here.impassable( dest ) || !here.can_put_items_ter_furn( dest ) ||
        here.has_furn( dest ) ) {
        sounds::sound( dest, 7, sounds::sound_t::combat,
                       _( "sound of a collision with an obstacle." ), true, "misc", "rc_car_hits_obstacle" );
        return;
    } else if( !here.add_item_or_charges( dest, *rc_car ).is_null() ) {
        tripoint_bub_ms src( c );
        //~ Sound of moving a remote controlled car
        sounds::sound( src, 6, sounds::sound_t::movement, _( "zzz…" ), true, "misc", "rc_car_drives" );
        player_character.mod_moves( -to_moves<int>( 1_seconds ) * 0.5 );
        here.i_rem( src, rc_car );
        // FIXME: migrate to abs
        player_character.set_value( "remote_controlling", tripoint_abs_ms{ dest.raw() } );
        return;
    }
}

static void pldrive( const tripoint_rel_ms &p )
{
    if( !g->check_safe_mode_allowed() ) {
        return;
    }
    vehicle *veh = g->remoteveh();
    bool remote = true;
    int part = -1;
    Character &player_character = get_player_character();
    map &here = get_map();
    if( !veh ) {
        if( const optional_vpart_position vp = here.veh_at( player_character.pos_bub() ) ) {
            veh = &vp->vehicle();
            part = vp->part_index();
        }
        remote = false;
    }
    if( !veh ) {
        dbg( D_ERROR ) << "game::pldrive: can't find vehicle!  Drive mode is now off.";
        debugmsg( "game::pldrive error: can't find vehicle!  Drive mode is now off." );
        player_character.in_vehicle = false;
        return;
    }
    if( veh->is_on_ramp && p.x() != 0 ) {
        add_msg( m_bad, _( "You can't turn the vehicle while on a ramp." ) );
        return;
    }
    if( !remote ) {
        const vehicle_part &vp = veh->part( part );
        const bool has_animal_controls = veh->part_with_feature( vp.mount, "CONTROL_ANIMAL", true ) >= 0;
        const bool has_controls = veh->part_with_feature( vp.mount, "CONTROLS", true ) >= 0;
        const bool has_animal = veh->has_engine_type( fuel_type_animal, false ) &&
                                veh->get_harnessed_animal( here );
        if( !has_controls && !has_animal_controls ) {
            add_msg( m_info, _( "You can't drive the vehicle from here.  You need controls!" ) );
            player_character.controlling_vehicle = false;
            return;
        } else if( !has_controls && has_animal_controls && !has_animal ) {
            add_msg( m_info, _( "You can't drive this vehicle without an animal to pull it." ) );
            player_character.controlling_vehicle = false;
            return;
        }
    } else {
        if( empty( veh->get_avail_parts( "REMOTE_CONTROLS" ) ) ) {
            add_msg( m_info, _( "Can't drive this vehicle remotely.  It has no working controls." ) );
            return;
        }
    }
    if( p.z() != 0 ) {
        if( !veh->can_control_in_air( player_character ) ) {
            player_character.add_msg_if_player( m_info, _( "You have no idea how to make the vehicle fly." ) );
            return;
        }
        if( !veh->is_flyable() ) {
            player_character.add_msg_if_player( m_info, _( "This vehicle doesn't look very airworthy." ) );
            return;
        }
    }
    if( p.z() == -1 ) {
        if( veh->check_heli_descend( here, player_character ) ) {
            player_character.add_msg_if_player( m_info, _( "You steer the vehicle into a descent." ) );
        } else {
            return;
        }
    } else if( p.z() == 1 ) {
        if( veh->check_heli_ascend( here,  player_character ) ) {
            player_character.add_msg_if_player( m_info, _( "You steer the vehicle into an ascent." ) );
        } else {
            return;
        }
    }
    if( !veh->is_flying_in_air() ) {
        if( !veh->can_control_on_land( player_character ) ) {
            player_character.add_msg_if_player( m_info, _( "You have no idea how to make the vehicle move." ) );
            return;
        }
    }
    veh->pldrive( here, get_avatar(), p.x(), p.y(), p.z() );
}

static void pldrive( point_rel_ms d )
{
    pldrive( tripoint_rel_ms( d, 0 ) );
}

static void open( const std::optional<tripoint_bub_ms> &target = std::nullopt )
{
    map &here = get_map();

    avatar &player_character = get_avatar();
    const std::optional<tripoint_bub_ms> openp_ = target ? target : choose_adjacent_highlight( here, _( "Open where?" ),
            pgettext( "no door, gate, curtain, etc.", "There is nothing that can be opened nearby." ),
            ACTION_OPEN, false );

    if( !openp_ ) {
        return;
    }
    const tripoint_bub_ms openp = *openp_;

    player_character.mod_moves( -to_moves<int>( 1_seconds ) );

    // Is a vehicle part here?
    if( const optional_vpart_position vp = here.veh_at( openp ) ) {
        vehicle *const veh = &vp->vehicle();
        // Check for potential thievery, and restore moves if action is canceled
        if( !veh->handle_potential_theft( player_character ) ) {
            player_character.mod_moves( to_moves<int>( 1_seconds ) );
            return;
        }
        // Check if vehicle has a part here that can be opened
        int openable = veh->next_part_to_open( vp->part_index() );
        if( openable >= 0 ) {
            // If player is inside vehicle, open the door/window/curtain
            const vehicle *player_veh = veh_pointer_or_null( here.veh_at( player_character.pos_bub() ) );
            const std::string part_name = veh->part( openable ).name();
            bool outside = !player_veh || player_veh != veh;
#if defined(TILES) && defined(ENABLE_FP3D)
            const int door = fp3d_door_activity::closed_vehicle_door( *veh, openable, outside );
#endif
            if( !outside ) {
                veh->open( here, openable );
                //~ %1$s - vehicle name, %2$s - part name
                player_character.add_msg_if_player( _( "You open the %1$s's %2$s." ), veh->name, part_name );
            } else {
                // Outside means we check if there's anything in that tile outside-openable.
                // If there is, we open everything on tile. This means opening a closed,
                // curtained door from outside is possible, but it will magically open the
                // curtains as well.
                int outside_openable = veh->next_part_to_open( vp->part_index(), true );
                if( outside_openable == -1 ) {
                    add_msg( m_info, _( "That %s can only be opened from the inside." ), part_name );
                    player_character.mod_moves( to_moves<int>( 1_seconds ) );
                } else {
                    veh->open_all_at( here, openable );
                    //~ %1$s - vehicle name, %2$s - part name
                    player_character.add_msg_if_player( _( "You open the %1$s's %2$s." ), veh->name, part_name );
                }
            }
#if defined(TILES) && defined(ENABLE_FP3D)
            if( door >= 0 && veh->part( door ).open ) {
                fp3d_compositor::player_activity_started( fp3d_player_model::activity_action::door_interact,
                        here.get_abs( openp ) );
            }
#endif
        } else {
            // If there are any OPENABLE parts here, they must be already open or locked
            if( const std::optional<vpart_reference> openable_part = vp.part_with_feature( "OPENABLE",
                    true ); openable_part.has_value() ) {
                const std::string name = openable_part->info().name();
                if( vp->vehicle().part( openable_part->part_index() ).locked ) {
                    add_msg( m_info, _( "That %s is locked." ), name );
                } else {
                    add_msg( m_info, _( "That %s is already open." ), name );
                }
            }
            player_character.mod_moves( to_moves<int>( 1_seconds ) );
        }
        return;
    }
    // Not a vehicle part, just a regular door
    bool didit = here.open_door( player_character, openp,
                                 !here.is_outside( player_character.pos_bub() ) );
    if( didit ) {
        player_character.add_msg_if_player( _( "You open the %s." ), here.name( openp ) );
    } else {
        const ter_str_id tid = here.ter( openp ).id();

        if( here.has_flag( ter_furn_flag::TFLAG_LOCKED, openp ) ) {
            add_msg( m_info, _( "The door is locked!" ) );
            return;
        } else if( tid.obj().close ) {
            // if the following message appears unexpectedly, the prior check was for t_door_o
            add_msg( m_info, _( "That door is already open." ) );
            player_character.mod_moves( to_moves<int>( 1_seconds ) );
            return;
        }
        add_msg( m_info, _( "No door there." ) );
        player_character.mod_moves( to_moves<int>( 1_seconds ) );
    }
}

static void close()
{
    map &here = get_map();

    if( const std::optional<tripoint_bub_ms> pnt = choose_adjacent_highlight(
                here, _( "Close where?" ),
                pgettext( "no door, gate, etc.", "There is nothing that can be closed nearby." ),
                ACTION_CLOSE, false ) ) {
        doors::close_door( here, get_player_character(), *pnt );
    }
}

static void set_next_option( const std::string &option )
{
    get_options().get_option( option ).setNext();
    get_options().save();
    add_msg( _( "Set %s to %s." ),
             get_options().get_option( option ).getMenuText(),
             get_options().get_option( option ).getValueName() );
}

static void auto_features_warn()
{
    if( !get_option<bool>( "AUTO_FEATURES" ) ) {
        const options_manager::cOpt &auto_features = get_options().get_option( "AUTO_FEATURES" );
        add_msg( _( "Warning: Options > %s > %s > %s set to %s." ),
                 auto_features.getPage(),
                 auto_features.getGroupName(),
                 auto_features.getMenuText(),
                 auto_features.getValueName()  // false in locale
               );
    }
}

// Establish or release a grab on a vehicle
static void grab( const std::optional<tripoint_bub_ms> &target = std::nullopt )
{
    avatar &you = get_avatar();
    map &here = get_map();

    if( you.get_grab_type() != object_type::NONE ) {
        if( const optional_vpart_position vp = here.veh_at( you.pos_bub() + you.grab_point ) ) {
            add_msg( _( "You release the %s." ), vp->vehicle().name );
        } else if( here.has_furn( you.pos_bub() + you.grab_point ) ) {
            add_msg( _( "You release the %s." ), here.furnname( you.pos_bub() + you.grab_point ) );
        }

        you.grab( object_type::NONE );
        return;
    }

    const bool live = get_creature_tracker().continuous_projection();
    const auto origin = you.pos_abs();
    const std::optional<tripoint_bub_ms> grabp_ = target ? target : choose_adjacent( _( "Grab where?" ) );
    if( !grabp_ ) {
        add_msg( _( "Never mind." ) );
        return;
    }
    tripoint_bub_ms grabp = *grabp_;
    if( live && ( realtime::modal_input_interrupted() || origin != you.pos_abs() ||
                  you.is_hauling() || you.in_vehicle || you.activity ||
                  grabp.z() != you.posz() || square_dist( you.pos_bub(), grabp ) > 1 ||
                  ( here.veh_at( grabp ) ? !realtime::hand_cart( here.veh_at( grabp )->vehicle() ) :
                   !here.has_furn( grabp ) ) ) ) {
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }

    if( grabp == you.pos_bub() ) {
        add_msg( _( "You get a hold of yourself." ) );
        you.grab( object_type::NONE );
        return;
    }

    const optional_vpart_position &vp = here.veh_at( grabp );
    // Object might not be on the same z level if on a ramp.
    if( !( vp || here.has_furn( grabp ) ) ) {
        if( here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, grabp ) ||
            here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, you.pos_bub() ) ) {
            grabp.z() += 1;
        } else if( here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, grabp ) ||
                   here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, you.pos_bub() ) ) {
            grabp.z() -= 1;
        }
    }

    if( vp ) {
        std::string veh_name = vp->vehicle().name;
        if( !vp->vehicle().handle_potential_theft( you ) ) {
            return;
        }
        if( vp.part_with_feature( VPFLAG_WALL_MOUNTED, false ) ) {
            add_msg( m_info, _( "You can't move that, it's attached to the wall." ) );
            return;
        }
        // Powergrids with more than one part are undraggable.
        // Offer to split the targeted part off onto its own, making it draggable.
        if( vp->vehicle().is_powergrid() && vp->vehicle().part_count() > 1 ) {
            if( !query_yn(
                    _( "That's part of a power grid.  Separate it from the grid so you can move it?" ) ) ) {
                return;
            }
            get_player_character().pause();
            vp->vehicle().separate_from_grid( &here, vp.value().mount_pos() );
            if( const optional_vpart_position &split_vp = here.veh_at( grabp ) ) {
                veh_name = split_vp->vehicle().name;
            } else {
                debugmsg( "Lost the part to drag after splitting power grid!" );
                return;
            }
        }
        if( vp->has_loaded_furniture() ) {
            furn_str_id furn( vp->part_with_feature( "FURNITURE_TIEDOWN",
                              true )->part().get_base().get_var( "tied_down_furniture" ) );
            if( query_yn( _( "Grab %s on %s?" ), furn->name(), veh_name ) ) {
                you.grab( object_type::FURNITURE_ON_VEHICLE, grabp - you.pos_bub() );
                add_msg( m_info, _( "You grab the %s loaded on the %s." ), furn->name(), veh_name );
                return;
            }
        }
        //solid vehicles can't be grabbed while boarded
        const optional_vpart_position vp_boarded = here.veh_at( you.pos_bub() );
        if( vp_boarded ) {
            if( &vp_boarded->vehicle() == &vp->vehicle() &&
                !empty( vp->vehicle().get_avail_parts( VPFLAG_OBSTACLE ) ) ) {
                add_msg( m_info, _( "You can't move the %s while you're boarding it." ), veh_name );
                return;
            }
        }
        you.grab( object_type::VEHICLE, grabp - you.pos_bub() );
        add_msg( _( "You grab the %s." ), veh_name );
    } else if( here.has_furn( grabp ) ) { // If not, grab furniture if present
        if( !here.furn( grabp ).obj().is_movable() ) {
            add_msg( _( "You can not grab the %s." ), here.furnname( grabp ) );
            return;
        }
        const auto furniture = here.furn( grabp );
        if( !g->warn_player_maybe_anger_local_faction( true ) ||
            ( live && ( realtime::modal_input_interrupted() || origin != you.pos_abs() ||
                        you.activity || here.furn( grabp ) != furniture || here.veh_at( grabp ) ) ) ) {
            return;
        }
        you.grab( object_type::FURNITURE, grabp - you.pos_bub() );
        if( !here.can_move_furniture( grabp, &you ) ) {
            add_msg( _( "You grab the %s. It feels really heavy." ), here.furnname( grabp ) );
        } else {
            add_msg( _( "You grab the %s." ), here.furnname( grabp ) );
        }
    } else { // TODO: grab mob? Captured squirrel = pet (or meat that stays fresh longer).
        add_msg( m_info, _( "There's nothing to grab there!" ) );
    }
}

static void haul()
{
    Character &player_character = get_player_character();

    uilist menu;

    const bool live = get_creature_tracker().continuous_projection();
    const auto origin = player_character.pos_abs();
    const auto interrupted = [&]() {
        return live && ( realtime::modal_input_interrupted() || player_character.pos_abs() != origin ||
                         player_character.is_dead_state() || player_character.in_sleep_state() ||
                         player_character.activity );
    };
    bool hauling = player_character.is_hauling();
    bool autohaul = player_character.is_autohauling();
    std::vector<item_location> &haul_list = player_character.haul_list;
    std::vector<item_location> haulable_items = get_map().get_haulable_items(
                player_character.pos_bub() );
    int haul_qty = haul_list.size();
    std::string &haul_filter = player_character.hauling_filter;


    std::string help_header =
        _( "Select items on current tile to haul with you as you move.\nIf autohaul is enabled, you will automatically add encountered items to the haul.\nYou can set a filter to limit which items are automatically added." );

    std::string status_header;
    if( hauling && autohaul ) {
        if( haul_qty == 0 ) {
            status_header =
                _( "You are currently not hauling any items, but autohaul is enabled, so any new items encountered on the ground will be hauled." );
        } else {
            status_header = string_format(
                                _( "You are currently hauling %d items.\nAutohaul is enabled, so any new items encountered on the ground will be hauled." ),
                                haul_qty );
        }
    }

    if( hauling && !autohaul ) {
        if( haul_qty == 0 ) {
            debugmsg( "Invalid hauling state: hauling enabled, nothing is being hauled, autohaul is off." );
        } else {
            status_header = string_format( _( "You are currently hauling %d items.\nAutohaul is disabled." ),
                                           haul_qty );
        }
    }

    if( !hauling ) {
        status_header =
            _( "You are currently not hauling.  Select items to haul or enable autohaul to start." );
    }

    if( status_header.empty() ) {
        debugmsg( "Failed to construct status header for haul interface" );
    }

    status_header += haul_filter.empty() ? _( "\nAutohaul filter not set." ) : string_format(
                         _( "\nAutohaul filter: %s" ), haul_filter );

    menu.text = help_header + "\n\n" + status_header;

    input_context ctxt = get_default_mode_input_context();
    std::vector<input_event> haul_keys = ctxt.keys_bound_to( "haul" );
    int haul_key = haul_keys.empty() ? '\\' : haul_keys.front().sequence.front();

    menu.entries.emplace_back( 0, hauling, hauling ? haul_key : 'h', _( "Stop hauling" ) );
    menu.entries.emplace_back( 1, !haulable_items.empty(), !hauling ? haul_key : 'h',
                               _( "Haul everything here" ) );
    menu.entries.emplace_back( 2, !haulable_items.empty(), 'p', _( "Choose items to haul" ) );
    menu.entries.emplace_back( 3, true, 'a',
                               autohaul ? _( "Disable autohaul" ) : _( "Enable autohaul" ) );
    menu.entries.emplace_back( 4, true, 'f', _( "Edit autohaul filter" ) );
    menu.entries.emplace_back( 9, true, 'c', _( "Cancel" ) );

    menu.query();
    if( interrupted() ) {
        return;
    }

    switch( menu.ret ) {
        case 0:
            player_character.stop_hauling();
            break;
        case 1:
            player_character.start_hauling( haulable_items );
            break;
        case 2: {
            inventory_haul_selector selector( player_character );
            selector.add_map_items( player_character.pos_bub() );
            selector.apply_selection( player_character.haul_list );
            selector.set_title( _( "Select items to haul" ) );
            selector.set_hint( _( "To select x items, type a number before selecting." ) );
            drop_locations result = selector.execute( true );
            if( interrupted() || ( live && result.empty() ) ) {
                return;
            }
            haulable_items.clear();
            for( const drop_location &dl : result ) {
                haulable_items.push_back( dl.first );
            }
            if( haulable_items != player_character.haul_list ) {
                player_character.suppress_autohaul = true;
            }
            player_character.start_hauling( haulable_items );
        }
        break;
        case 3:
            autohaul ? player_character.stop_autohaul() : player_character.start_autohaul();
            break;
        case 4:
            string_input_popup()
            .title( _( "Filter:" ) )
            .width( 55 )
            .description( item_filter_rule_string( item_filter_type::FILTER ) )
            .desc_color( c_white )
            .identifier( "item_filter" )
            .max_length( 256 )
            .edit( player_character.hauling_filter );
            break;
        case 9:
        default:
            break;
    }
}

static void haul_toggle()
{
    get_avatar().toggle_hauling();
}

static void smash( const std::optional<tripoint_bub_ms> &target = std::nullopt, bool pulp_corpses = true )
{
    const bool allow_floor_bash = debug_mode; // Should later become "true"
    const std::optional<tripoint_bub_ms> smashp_ = target ? target :
            choose_adjacent( _( "Smash where?" ), allow_floor_bash );
    if( !smashp_ ) {
        return;
    }
    tripoint_bub_ms smashp = *smashp_;

    // Little hack: If there's a smashable corpse, it'll always be bashed first. So don't bother warning about
    // terrain smashing unless it's actually possible.
    bool smashable_corpse_at_target = false;
    for( const item &maybe_corpse : get_map().i_at( smashp ) ) {
        if( maybe_corpse.can_revive() ) {
            smashable_corpse_at_target = true;
            break;
        }
    }

    if( ( !pulp_corpses || !smashable_corpse_at_target ) &&
        !g->warn_player_maybe_anger_local_faction( true ) ) {
        return; // player declined to smash faction's stuff
    }

    avatar &player_character = get_avatar();
    avatar::smash_result res = player_character.smash( smashp, pulp_corpses );
#if defined(ENABLE_FP3D)
    if( target && res.did_smash ) {
        fp3d_compositor::melee_swing();
    }
#endif
    // Realtime players choose repeated work explicitly from the target menu.
    if( !target && !get_creature_tracker().continuous_projection() && res.did_smash && !res.success &&
        res.resistance > 0 && res.skill >= res.resistance &&
        query_yn( _( "Keep smashing until destroyed?" ) ) ) {
        player_character.assign_activity( bash_activity_actor( smashp ) );
    }
}

#if defined(TILES) && defined(ENABLE_FP3D)
void fp3d_interaction::smash_context_object( const tripoint_bub_ms &p )
{
    smash( p, false );
}
#endif

namespace
{
int smash_base_cost( avatar &who )
{
    return !who.is_armed() ? 80 : who.get_wielded_item()->attack_time( who ) * 0.8;
}

int live_smash_cost( avatar &who )
{
    const float multiplier = 1.0f / who.exertion_adjusted_move_multiplier( MODERATE_EXERCISE );
    return std::max( 1, static_cast<int>( smash_base_cost( who ) * multiplier ) );
}

bool object_bash_site( const avatar &who, const map &here, creature_tracker &creatures,
                       const tripoint_bub_ms &p )
{
    if( !creatures.continuous_projection() || who.is_dead_state() || who.in_sleep_state() ||
        who.is_mounted() || who.in_vehicle || who.controlling_vehicle ||
        who.has_flag( json_character_flag( "CANNOT_ATTACK" ) ) ||
        !here.inbounds( p ) || p.z() != who.posz() || square_dist( who.pos_bub( here ), p ) != 1 ||
        here.veh_at( p ) || !here.is_bashable_ter_furn( p ) || creatures.creature_at( p ) ||
        !who.sees( here, p ) ) {
        return false;
    }
    // A field takes priority in avatar::smash. Do not redirect a selected
    // piece of furniture to a field that appeared during the swing.
    for( const auto &entry : here.field_at( p ) ) {
        if( entry.first->bash_info ) {
            return false;
        }
    }
    return true;
}

bool same_bash_target( avatar &who, const map &here, creature_tracker &creatures )
{
    const auto &job = who.activity;
    if( job.id().str() != "ACT_BASH" || job.str_values.size() != 3 ||
        job.str_values.front() != "realtime_bash" || job.coords.size() != 1 ||
        job.coords.front() != who.pos_abs() || !here.inbounds( job.placement ) ||
        !dynamic_cast<const bash_activity_actor *>( job.get_actor() ) ) {
        return false;
    }
    const auto p = here.get_bub( job.placement );
    const auto held = who.get_wielded_item();
    return ( job.targets.empty() ? !held : job.targets.size() == 1 && held &&
             job.targets.front() && job.targets.front().get_item() == held.get_item() ) &&
           job.str_values[1] == here.ter( p ).id().str() &&
           job.str_values[2] == here.furn( p ).id().str() &&
           object_bash_site( who, here, creatures, p );
}
} // namespace

bool realtime::start_object_bash( avatar &who, map &here, creature_tracker &creatures,
                                  const tripoint_bub_ms &tile, bool repeat )
{
    if( who.activity || !object_bash_site( who, here, creatures, tile ) ) {
        return false;
    }
    player_activity job{ bash_activity_actor( tile ) };
    job.placement = here.get_abs( tile );
    job.coords.push_back( who.pos_abs() );
    job.str_values = { "realtime_bash", here.ter( tile ).id().str(), here.furn( tile ).id().str() };
    if( const auto held = who.get_wielded_item() ) {
        job.targets.push_back( held );
    }
    if( !repeat ) {
        job.values.push_back( 1 );
    }
    job.moves_total = job.moves_left = live_smash_cost( who );
    who.assign_activity( job );
    return true;
}

void realtime::advance_object_bash( avatar &who, map &here, creature_tracker &creatures, int moves )
{
    auto &job = who.activity;
    if( job.id().str() != "ACT_BASH" ) {
        return;
    }
    if( job.moves_left <= 0 || job.moves_left > job.moves_total ||
        !same_bash_target( who, here, creatures ) ) {
        who.cancel_activity();
        return;
    }
    who.set_activity_level( MODERATE_EXERCISE );
    job.moves_left -= std::min( std::max( 0, moves ), job.moves_left );
    if( job.moves_left > 0 ) {
        return;
    }

    // The fixed step has already paid for this swing. Keep all other native
    // effects, including noise, wear, stamina and terrain destruction.
    const int before = who.get_moves();
    auto p = here.get_bub( job.placement );
    const auto result = who.smash( p, false );
    who.set_moves( before );
    if( job.id().str() != "ACT_BASH" ) {
        return; // Damage or another callback already interrupted the activity.
    }
    if( result.success || job.get_value( 0, 0 ) == 1 ) {
        job = player_activity();
    } else if( !result.did_smash || result.resistance < 0 || result.skill < result.resistance ||
               !same_bash_target( who, here, creatures ) ) {
        add_msg( m_info, _( "You're no longer able to make progress smashing here." ) );
        who.cancel_activity();
    } else {
        job.moves_total = job.moves_left = live_smash_cost( who );
    }
}

avatar::smash_result avatar::smash( tripoint_bub_ms &smashp, bool pulp_corpses )
{
    avatar::smash_result ret;
    ret.did_smash = false;
    ret.success = false;
    ret.skill = -1;
    ret.resistance = -1;

    map &here = get_map();
#if defined(TILES) && defined(ENABLE_FP3D)
    const item_location model_weapon = get_wielded_item();
    const auto model_swing = model_weapon ? fp3d_player_model::melee_activity( *model_weapon ) :
                             fp3d_player_model::activity_action::unarmed_punch;
    on_out_of_scope report_model_swing( [&] {
        if( ret.did_smash && this == &get_avatar() ) {
            fp3d_compositor::player_activity_started( model_swing, here.get_abs( smashp ) );
        }
    } );
#endif
    if( is_mounted() ) {
        auto *mons = mounted_creature.get();
        if( mons->has_flag( mon_flag_RIDEABLE_MECH ) ) {
            if( !mons->check_mech_powered() ) {
                add_msg( m_bad, _( "Your %s refuses to move as its batteries have been drained." ),
                         mons->get_name() );
                return ret;
            }
        }
    }
    const int move_cost = smash_base_cost( *this );
    bool mech_smash = false;
    int smashskill = smash_ability();
    ret.skill = smashskill;
    if( is_mounted() ) {
        mech_smash = true;
    }

    bool smash_floor = false;
    if( smashp.z() != posz() ) {
        if( smashp.z() > posz() ) {
            // TODO: Knock on the ceiling
            return ret;
        }

        smashp.z() = posz();
        smash_floor = true;
    }

    get_event_bus().send<event_type::character_smashes_tile>(
        getID(), here.ter( smashp ).id(), here.furn( smashp ).id() );
    if( is_mounted() ) {
        monster *crit = mounted_creature.get();
        if( crit->has_flag( mon_flag_RIDEABLE_MECH ) ) {
            crit->use_mech_power( 3_kJ );
        }
    }
    for( std::pair<const field_type_id, field_entry> &fd_to_smsh : here.field_at( smashp ) ) {
        const std::optional<map_fd_bash_info> &bash_info = fd_to_smsh.first->bash_info;
        if( !bash_info ) {
            continue;
        }
        if( ( smashskill < bash_info->str_min && one_in( 10 ) ) || fd_to_smsh.first->indestructible ) {
            add_msg( m_neutral, _( "You don't seem to be damaging the %s." ), fd_to_smsh.first->get_name() );
            ret.did_smash = true;
            return ret;
        } else if( smashskill >= rng( bash_info->str_min, bash_info->str_max ) ) {
            sounds::sound( smashp, bash_info->sound_vol, sounds::sound_t::combat, bash_info->sound, true,
                           "smash",
                           "field" );
            here.remove_field( smashp, fd_to_smsh.first );
            here.spawn_items( smashp, item_group::items_from( bash_info->drop_group, calendar::turn ) );
            if( !bash_info->destroyed_field.first.is_null() ) {
                here.add_field( smashp, bash_info->destroyed_field.first, bash_info->destroyed_field.second );
            }
            mod_moves( - bash_info->fd_bash_move_cost );
            add_msg( m_info, bash_info->field_bash_msg_success.translated() );
            ret.did_smash = true;
            ret.success = true;
            return ret;
        } else {
            sounds::sound( smashp, bash_info->sound_fail_vol, sounds::sound_t::combat, bash_info->sound_fail,
                           true, "smash",
                           "field" );

            ret.resistance = bash_info->str_min;
            ret.did_smash = true;
            return ret;
        }
        if( ret.did_smash && !bash_info->hit_field.first.is_null() ) {
            here.add_field( smashp, bash_info->hit_field.first, bash_info->hit_field.second );
        }
    }

    bool should_pulp = false;
    for( const item &maybe_corpse : here.i_at( smashp ) ) {
        if( maybe_corpse.can_revive() ) {
            should_pulp = true; // There is at least one corpse to pulp
        }
    }

    if( pulp_corpses && should_pulp ) {
        assign_activity( pulp_activity_actor( here.get_abs( smashp ) ) );
        return ret; // don't smash terrain if we've smashed a corpse
    }

    vehicle *veh = veh_pointer_or_null( here.veh_at( smashp ) );
    if( veh != nullptr ) {
        if( !veh->handle_potential_theft( *this ) ) {
            return ret;
        }
    }

    if( !has_weapon() ) {
        std::pair<bodypart_id, int> best_part_to_smash = this->best_part_to_smash();
        if( best_part_to_smash.first != bodypart_str_id::NULL_ID() && here.is_bashable( smashp ) ) {
            std::string name_to_bash = _( "thing" );
            if( here.is_bashable_furn( smashp ) ) {
                name_to_bash = here.furnname( smashp );
            } else if( here.is_bashable_ter( smashp ) ) {
                name_to_bash = here.tername( smashp );
            }
            if( !best_part_to_smash.first->smash_message.empty() ) {
                add_msg( best_part_to_smash.first->smash_message, name_to_bash );
            } else {
                add_msg( _( "You use your %s to smash the %s." ),
                         body_part_name_accusative( best_part_to_smash.first ), name_to_bash );
            }
        }
    }

    const bash_params bash_result = here.bash( smashp, smashskill, false, false, smash_floor );
    // Weariness scaling
    float weary_mult = 1.0f;
    item_location weapon = used_weapon();
    if( bash_result.did_bash ) {
        ret.did_smash = true;
        if( !mech_smash ) {
            set_activity_level( MODERATE_EXERCISE );
            handle_melee_wear( weapon );
            weary_mult = 1.0f / exertion_adjusted_move_multiplier( MODERATE_EXERCISE );

            const int mod_sta = 2 * get_standard_stamina_cost();
            burn_energy_arms( mod_sta );

            if( static_cast<int>( get_skill_level( skill_melee ) ) == 0 ) {
                practice( skill_melee, rng( 0, 1 ) * rng( 0, 1 ) );
            }
            if( weapon ) {
                const int glass_portion = weapon->made_of( material_glass );
                float glass_fraction = glass_portion / static_cast<float>( weapon->type->mat_portion_total );
                if( std::isnan( glass_fraction ) || glass_fraction > 1.f ) {
                    glass_fraction = 0.f;
                }
                const int vol = weapon->volume() * glass_fraction / 250_ml;
                if( glass_portion && rng( 0, vol + 3 ) < vol ) {
                    add_msg( m_bad, _( "Your %s shatters!" ), weapon->tname() );
                    weapon->spill_contents( pos_bub() );
                    sounds::sound( pos_bub(), 24, sounds::sound_t::combat, "CRACK!", true, "smash",
                                   "glass" );
                    deal_damage( nullptr, bodypart_id( "hand_r" ), damage_instance( damage_cut,
                                 rng( 0,
                                      vol ) ) );
                    if( vol > 20 ) {
                        // Hurt left arm too, if it was big
                        deal_damage( nullptr, bodypart_id( "hand_l" ), damage_instance( damage_cut,
                                     rng( 0, static_cast<int>( vol * .5 ) ) ) );
                    }
                    remove_weapon();
                    check_dead_state( &here );
                }
            }
        }
        mod_moves( -move_cost * weary_mult );
        recoil = MAX_RECOIL;

        if( bash_result.success ) {
            ret.success = true;
            // Bash results in destruction of target
            g->draw_async_anim( smashp, "bash_complete", "X", c_light_gray );
        } else if( smashskill >= here.bash_resistance( smashp ) ) {
            // Bash effective but target not yet destroyed
            ret.resistance = here.bash_resistance( smashp );
            g->draw_async_anim( smashp, "bash_effective", "/", c_light_gray );
        } else {
            // Bash not effective
            g->draw_async_anim( smashp, "bash_ineffective" );
            if( one_in( 10 ) ) {
                if( here.has_furn( smashp ) && here.furn( smashp ).obj().bash ) {
                    // %s is the smashed furniture
                    add_msg( m_neutral, _( "You don't seem to be damaging the %s." ), here.furnname( smashp ) );
                } else {
                    // %s is the smashed terrain
                    add_msg( m_neutral, _( "You don't seem to be damaging the %s." ), here.tername( smashp ) );
                }
            }
        }

    } else {
        add_msg( _( "There's nothing there to smash!" ) );
    }

    return ret;
}

static int try_set_alarm( const Character &who )
{
    uilist as_m;
    const bool already_set = who.has_effect( effect_alarm_clock );

    as_m.text = already_set ?
                _( "You already have an alarm set.  What do you want to do?" ) :
                _( "You have an alarm clock.  What do you want to do?" );

    as_m.entries.emplace_back( 0, true, 'w', already_set ?
                               _( "Keep the alarm and wait a while" ) :
                               _( "Wait a while" ) );
    as_m.entries.emplace_back( 1, true, 'a', already_set ?
                               _( "Change your alarm" ) :
                               _( "Set an alarm for later" ) );
    as_m.query();

    return as_m.ret;
}

static void wait( avatar &player_character, std::optional<time_duration> duration = std::nullopt )
{
    std::map<int, time_duration> durations;
    uilist as_m;
    bool setting_alarm = false;
    map &here = get_map();
    const bool live = get_creature_tracker().continuous_projection();
    const auto origin = player_character.pos_abs();
    const auto needs_control = [&]() {
        const vehicle *controlled = g->remoteveh();
        if( !controlled && player_character.controlling_vehicle ) {
            controlled = veh_pointer_or_null( here.veh_at( player_character.pos_bub() ) );
        }
        if( !controlled || controlled->can_use_rails( here ) ) {
            return false;
        }
        const vehicle &veh = *controlled;
        return veh.is_flying_in_air() || veh.is_falling || veh.velocity ||
               ( veh.cruise_velocity && ( ( veh.is_watercraft() && veh.can_float( here ) ) ||
                                          veh.sufficient_wheel_config() ) ) ||
               ( veh.is_in_water( true ) && !veh.can_float( here ) );
    };
    const auto interrupted = [&]() {
        return live && ( realtime::modal_input_interrupted() || player_character.is_dead_state() ||
                         player_character.in_sleep_state() || player_character.activity ||
                         player_character.pos_abs() != origin || needs_control() );
    };
    if( needs_control() ) {
        if( live ) {
            add_msg( m_info, _( "You can't pass time while controlling a moving vehicle." ) );
        } else {
            popup( _( "You can't pass time while controlling a moving vehicle." ) );
        }
        return;
    }

    const auto assign_wait = [&]( const activity_id &type, const time_duration &time ) {
        player_activity job( type, to_moves<int>( time ), 0 );
        if( live && type == ACT_WAIT_WEATHER ) {
            job.str_values = { get_weather().weather_id.str() };
        }
        player_character.assign_activity( job );
    };
    if( duration ) {
        assign_wait( ACT_WAIT, *duration );
        return;
    }

    realtime::scoped_menu_target guard( [&] {
        return !interrupted() && ( !live || !setting_alarm || player_character.has_alarm_clock() );
    } );
    if( player_character.has_alarm_clock() ) {
        const int alarm_query = try_set_alarm( player_character );
        if( interrupted() || alarm_query == UILIST_CANCEL ) {
            return;
        }
        setting_alarm = alarm_query == 1;
    }

    const time_point opened = calendar::turn;
    const bool has_watch = player_character.has_watch() || setting_alarm;

    const auto add_menu_item = [ &as_m, &durations, has_watch ]
                               ( int retval, int hotkey, const std::string &caption = "",
    const time_duration &duration = time_duration::from_turns( calendar::INDEFINITELY_LONG ) ) {

        std::string text( caption );

        if( has_watch && duration != time_duration::from_turns( calendar::INDEFINITELY_LONG ) ) {
            const std::string dur_str( to_string( duration ) );
            text += ( text.empty() ? dur_str : string_format( " (%s)", dur_str ) );
        }
        as_m.addentry( retval, true, hotkey, text );
        durations.emplace( retval, duration );
    };

    if( setting_alarm ) {

        add_menu_item( 0, '0', "", 30_minutes );

        for( int i = 1; i <= 9; ++i ) {
            // Dawn already uses result 9. Keep the numeric hotkey for nine hours.
            add_menu_item( live && i == 9 ? 15 : i, '0' + i, "", i * 1_hours );
        }

    } else {
        if( player_character.get_stamina() < player_character.get_stamina_max() ) {
            as_m.addentry( 14, true, 'w', _( "Wait until you catch your breath" ) );
            durations.emplace( 14, 15_minutes ); // to hide it from showing
        }
        add_menu_item( 1, '1', !has_watch ? _( "Wait 20 heartbeats" ) : "", 20_seconds );
        add_menu_item( 2, '2', !has_watch ? _( "Wait 60 heartbeats" ) : "", 1_minutes );
        add_menu_item( 3, '3', !has_watch ? _( "Wait 300 heartbeats" ) : "", 5_minutes );
        add_menu_item( 4, '4', !has_watch ? _( "Wait 1800 heartbeats" ) : "", 30_minutes );

        if( has_watch ) {
            add_menu_item( 5, '5', "", 1_hours );
            add_menu_item( 6, '6', "", 2_hours );
            add_menu_item( 7, '7', "", 3_hours );
            add_menu_item( 8, '8', "", 6_hours );
        }
    }

    if( here.get_abs_sub().z() >= 0 || has_watch ) {
        const time_point last_midnight = calendar::turn - time_past_midnight( calendar::turn );
        const auto diurnal_time_before = []( const time_point & p ) {
            // Either the given time is in the future (e.g. waiting for sunset while it's early morning),
            // than use it directly. Otherwise (in the past), add a single day to get the same time tomorrow
            // (e.g. waiting for sunrise while it's noon).
            const time_point target_time = p > calendar::turn ? p : p + 1_days;
            return target_time - calendar::turn;
        };

        add_menu_item( 9,  'd',
                       setting_alarm ? _( "Set alarm for dawn" ) : _( "Wait till daylight" ),
                       diurnal_time_before( daylight_time( calendar::turn ) ) );
        add_menu_item( 10,  'n',
                       setting_alarm ? _( "Set alarm for noon" ) : _( "Wait till noon" ),
                       diurnal_time_before( last_midnight + 12_hours ) );
        add_menu_item( 11,  'k',
                       setting_alarm ? _( "Set alarm for dusk" ) : _( "Wait till night" ),
                       diurnal_time_before( night_time( calendar::turn ) ) );
        add_menu_item( 12, 'm',
                       setting_alarm ? _( "Set alarm for midnight" ) : _( "Wait till midnight" ),
                       diurnal_time_before( last_midnight ) );
        if( setting_alarm ) {
            if( player_character.has_effect( effect_alarm_clock ) ) {
                add_menu_item( 13, 'x', _( "Cancel the currently set alarm." ),
                               0_turns );
            }
        } else {
            add_menu_item( 13, 'W', _( "Wait till weather changes" ) );
        }
    }

    // NOLINTNEXTLINE(cata-text-style): spaces required for concatenation
    as_m.text = has_watch ? string_format( _( "It's %s now.  " ),
                                           to_string_time_of_day( calendar::turn ) ) : "";
    as_m.text += setting_alarm ? _( "Set alarm for when?" ) : _( "Wait for how long?" );
    as_m.query(); /* calculate key and window variables, generate window, and loop until we get a valid answer */

    const auto dur_iter = durations.find( as_m.ret );
    if( dur_iter == durations.end() || interrupted() ||
        ( live && setting_alarm && !player_character.has_alarm_clock() ) ) {
        return;
    }
    time_duration time_to_wait = dur_iter->second;
    if( live ) {
        const auto selected = realtime::wait_duration( time_to_wait, as_m.ret >= 9 && as_m.ret <= 12,
                              opened, calendar::turn );
        if( !selected ) {
            add_msg( m_info, fp3d_ui::text( "That time has already passed.", "所选时间已过。" ) );
            return;
        }
        time_to_wait = *selected;
    }

    if( setting_alarm ) {
        // Setting alarm
        player_character.remove_effect( effect_alarm_clock );
        if( as_m.ret == 13 ) {
            add_msg( _( "You cancel your alarm." ) );
        } else {
            // Live alarms can be just one calendar second away. Defer
            // their first callback to the clock so they cannot ring twice.
            player_character.add_effect( effect_alarm_clock, time_to_wait, false, 0, false, live );
            add_msg( _( "You set your alarm." ) );
        }

    } else {
        // Waiting
        activity_id actType;
        if( as_m.ret == 13 ) {
            actType = ACT_WAIT_WEATHER;
        } else if( as_m.ret == 14 ) {
            actType = ACT_WAIT_STAMINA;
        } else {
            actType = ACT_WAIT;
        }

        if( actType == ACT_WAIT_STAMINA ) {
            player_character.assign_activity( wait_stamina_activity_actor() );
        } else {
            assign_wait( actType, time_to_wait );
        }
    }
}

static void sleep()
{
    avatar &player_character = get_avatar();
    const bool live = get_creature_tracker().continuous_projection();
    const tripoint_abs_ms resting_place = player_character.pos_abs();
    const auto interrupted = [&]() {
        return live && ( realtime::modal_input_interrupted() || player_character.is_dead_state() ||
                         player_character.activity || player_character.in_sleep_state() ||
                         player_character.pos_abs() != resting_place || player_character.is_mounted() ||
                         has_vehicle_control( player_character ) );
    };
    if( has_vehicle_control( player_character ) ) {
        add_msg( m_info, _( "You can't sleep while controlling a vehicle." ) );
        return;
    }
    if( player_character.is_mounted() ) {
        add_msg( m_info, _( "You cannot sleep while mounted." ) );
        return;
    }

    const map &here = get_map();
    const tripoint_bub_ms &p = player_character.pos_bub();
    const optional_vpart_position vp = here.veh_at( p );
    const comfort_data::response &comfort = player_character.get_comfort_at( p );
    if( !vp && comfort.data->human_or_impossible() ) {
        if( here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, p ) ) {
            add_msg( m_info, _( "You cannot sleep while swimming." ) );
            return;
        }
        if( here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, p ) ) {
            add_msg( m_info, _( "You cannot sleep while airborne." ) );
            return;
        }
    }

    uilist as_m;
    as_m.title = _( "Are you sure you want to sleep?" );
    // (Y)es/(S)ave before sleeping/(N)o
    as_m.entries.emplace_back( 0, true,
                               get_option<bool>( "FORCE_CAPITAL_YN" ) ? 'Y' : 'y',
                               _( "Yes." ) );
    as_m.entries.emplace_back( 1, g->get_moves_since_last_save(),
                               get_option<bool>( "FORCE_CAPITAL_YN" ) ? 'S' : 's',
                               _( "Yes, and save game before sleeping." ) );
    as_m.entries.emplace_back( 2, true,
                               get_option<bool>( "FORCE_CAPITAL_YN" ) ? 'N' : 'n',
                               _( "No." ) );

    // List all active items, bionics or mutations so player can deactivate them
    std::vector<std::string> active;
    for( item_location &it : player_character.all_items_loc() ) {
        if( it->has_flag( flag_LITCIG ) || ( it->active && it->ammo_sufficient( &player_character ) &&
                                             it->is_tool() && !it->has_flag( flag_SLEEP_IGNORE ) ) ) {
            active.push_back( it->tname() );
        }
    }
    for( int i = 0; i < player_character.num_bionics(); i++ ) {
        const bionic &bio = player_character.bionic_at_index( i );
        if( !bio.powered ) {
            continue;
        }

        // some bionics
        // bio_alarm is useful for waking up during sleeping
        if( bio.info().has_flag( STATIC( json_character_flag( "BIONIC_SLEEP_FRIENDLY" ) ) ) ) {
            continue;
        }

        const bionic_data &info = bio.info();
        if( info.power_over_time > 0_kJ ) {
            active.push_back( info.name.translated() );
        }
    }
    for( auto &mut : player_character.get_functioning_mutations() ) {
        const mutation_branch &mdata = mut.obj();
        if( mdata.cost > 0 && player_character.has_active_mutation( mut ) ) {
            active.push_back( player_character.mutation_name( mut ) );
        }
    }

    // check for deactivating any currently played music instrument.
    for( item *&item : player_character.inv_dump() ) {
        if( item->active && item->get_use( "musical_instrument" ) != nullptr ) {
            player_character.add_msg_if_player( _( "You stop playing your %s before trying to sleep." ),
                                                item->tname() );
            // deactivate instrument
            item->active = false;
        }
    }

    // ask for deactivation
    std::stringstream data;
    if( !active.empty() ) {
        as_m.selected = 2;
        data << _( "You may want to extinguish or turn off:" ) << std::endl;
        for( auto &a : active ) {
            data << "<color_red>" << a << "</color>" << std::endl;
        }
        as_m.text = data.str();
    }

    /* Calculate key and window variables, generate window,
       and loop until we get a valid answer. */
    as_m.query();

    if( interrupted() ) {
        return;
    }
    if( as_m.ret == 1 ) {
        g->quicksave();
    } else if( as_m.ret == 2 || as_m.ret < 0 ) {
        return;
    }

    if( !g->warn_player_maybe_anger_local_faction( false, true ) || interrupted() ) {
        return; // player declined to annoy locals by illegally sleeping in their territory
    }

    time_duration try_sleep_dur = 24_hours;
    std::string deaf_text;
    if( player_character.is_deaf() && !player_character.has_flag( json_flag_ALARMCLOCK ) ) {
        deaf_text = _( "<color_c_red> (DEAF!)</color>" );
    }
    if( player_character.has_alarm_clock() ) {
        /* Reuse menu to ask player whether they want to set an alarm. */
        bool can_hibernate = player_character.get_hunger() < -60 &&
                             player_character.has_active_mutation( trait_HIBERNATE );

        as_m.reset();
        as_m.text = can_hibernate ?
                    _( "You're engorged to hibernate.  The alarm would only attract attention.  "
                       "Set an alarm anyway?" ) :
                    _( "You have an alarm clock.  Set an alarm?" );
        as_m.text += deaf_text;

        as_m.entries.emplace_back( 0, true,
                                   get_option<bool>( "FORCE_CAPITAL_YN" ) ? 'N' : 'n',
                                   _( "No, don't set an alarm." ) );

        for( int i = 3; i <= 9; ++i ) {
            as_m.entries.emplace_back( i, true, '0' + i,
                                       string_format( _( "Set alarm to wake up in %i hours." ), i ) + deaf_text );
        }

        as_m.query();
        if( interrupted() || ( live && as_m.ret >= 3 && !player_character.has_alarm_clock() ) ) {
            return;
        }
        if( as_m.ret >= 3 && as_m.ret <= 9 ) {
            player_character.add_effect( effect_alarm_clock, 1_hours * as_m.ret );
            try_sleep_dur = 1_hours * as_m.ret + 1_turns;
        } else if( as_m.ret < 0 ) {
            return;
        }
    }

    if( !live ) {
        player_character.set_moves( 0 );
    }
    player_character.try_to_sleep( try_sleep_dur );
}

static void loot()
{
    enum ZoneFlags {
        None = 1,
        SortLoot = 2,
        SortLootStatic = 4,
        SortLootPersonal = 8,
        FertilizePlots = 16,
        ConstructPlots = 64,
        MultiFarmPlots = 128,
        Multichoptrees = 256,
        Multichopplanks = 512,
        Multideconvehicle = 1024,
        Multirepairvehicle = 2048,
        MultiButchery = 4096,
        MultiMining = 8192,
        MultiDis = 16384,
        MultiMopping = 32768,
        UnloadLoot = 65536,
        TidyUp = 131072,
        MultiFishing = 262144
    };

    Character &player_character = get_player_character();
    int flags = 0;
    zone_manager &mgr = zone_manager::get_manager();
    const bool has_fertilizer = player_character.cache_has_item_with( flag_FERTILIZER );

    const bool live = get_creature_tracker().continuous_projection();
    if( !live ) {
        // Classic sorting temporarily disables zones outside its scope.
        mgr.reset_disabled();
    }

    // cache should only happen if we have personal zones defined
    if( mgr.has_personal_zones() ) {
        mgr.cache_data();
    }

    // Manually update vehicle cache.
    // In theory this would be handled by the related activity (activity_on_turn_move_loot())
    // but with a stale cache we never get that far.
    mgr.cache_vzones();

    flags |= g->check_near_zone( zone_type_LOOT_UNSORTED,
                                 player_character.pos_bub() ) ? SortLoot : 0;
    flags |= g->check_near_zone( zone_type_UNLOAD_ALL, player_character.pos_bub() ) ||
             g->check_near_zone( zone_type_STRIP_CORPSES, player_character.pos_bub() ) ? UnloadLoot : 0;
    if( g->check_near_zone( zone_type_FARM_PLOT, player_character.pos_bub() ) ) {
        flags |= FertilizePlots;
        flags |= MultiFarmPlots;
    }
    flags |= g->check_near_zone( zone_type_CONSTRUCTION_BLUEPRINT,
                                 player_character.pos_bub() ) ? ConstructPlots : 0;

    flags |= g->check_near_zone( zone_type_CHOP_TREES,
                                 player_character.pos_bub() ) ? Multichoptrees : 0;
    flags |= g->check_near_zone( zone_type_LOOT_WOOD,
                                 player_character.pos_bub() ) ? Multichopplanks : 0;
    flags |= g->check_near_zone( zone_type_VEHICLE_DECONSTRUCT,
                                 player_character.pos_bub() ) ? Multideconvehicle : 0;
    flags |= g->check_near_zone( zone_type_VEHICLE_REPAIR,
                                 player_character.pos_bub() ) ? Multirepairvehicle : 0;
    flags |= g->check_near_zone( zone_type_LOOT_CORPSE,
                                 player_character.pos_bub() ) ? MultiButchery : 0;
    flags |= g->check_near_zone( zone_type_MINING, player_character.pos_bub() ) ? MultiMining : 0;
    flags |= g->check_near_zone( zone_type_DISASSEMBLE,
                                 player_character.pos_bub() ) ? MultiDis : 0;
    flags |= g->check_near_zone( zone_type_MOPPING, player_character.pos_bub() ) ? MultiMopping : 0;
    if( live && g->check_near_zone( zone_type_id( "FISHING_SPOT" ), player_character.pos_bub() ) ) {
        flags |= MultiFishing;
    }
    if( flags == 0 ) {
        add_msg( m_info, _( "There is no compatible zone nearby." ) );
        add_msg( m_info, _( "Compatible zones are %s and %s" ),
                 mgr.get_name_from_type( zone_type_LOOT_UNSORTED ),
                 mgr.get_name_from_type( zone_type_FARM_PLOT ) );
        return;
    }

    auto wrap60 = []( const std::string & text ) {
        return string_join( foldstring( text, 60 ), "\n" );
    };

    uilist menu;
    menu.title = _( "Pick action:" );
    menu.desc_enabled = true;

    if( flags & SortLoot ) {
        menu.addentry_desc( SortLootStatic, true, 'o', _( "Sort out my loot (static zones only)" ),
                            wrap60( _( "Sorts out the loot from Loot: Unsorted zone to nearby appropriate Loot zones ignoring personal zones.  Uses empty space in your inventory or utilizes a cart, if you are holding one." ) ) );
        menu.addentry_desc( SortLootPersonal, true, 'O', _( "Sort out my loot (personal zones only)" ),
                            wrap60( _( "Sorts out the loot from Loot: Unsorted zone to nearby appropriate Loot zones ignoring static zones.  Uses empty space in your inventory or utilizes a cart, if you are holding one." ) ) );
        menu.addentry_desc( SortLoot, true, 'I', _( "Sort out my loot (all)" ),
                            wrap60( _( "Sorts out the loot from Loot: Unsorted zone to nearby appropriate Loot zones.  Uses empty space in your inventory or utilizes a cart, if you are holding one." ) ) );
    }

    if( live && ( flags & SortLoot ) ) {
        menu.addentry_desc( TidyUp, true, 't', fp3d_ui::text( "Return work items", "归还作业物品" ),
                            wrap60( fp3d_ui::text( "Return your marked work items to an unsorted loot zone.",
                                                  "将标记为你作业所用的物品送回未分类战利品区域。" ) ) );
    }
    if( flags & UnloadLoot ) {
        menu.addentry_desc( UnloadLoot, true, 'U', _( "Unload nearby containers" ),
                            wrap60( _( "Unloads any corpses or containers that are in their respective zones." ) ) );
    }

    if( flags & FertilizePlots ) {
        menu.addentry_desc( FertilizePlots, has_fertilizer, 'f',
                            !has_fertilizer ? _( "Fertilize plots… you don't have any fertilizer" ) : _( "Fertilize plots" ),
                            wrap60( _( "Fertilize any nearby Farm: Plot zones." ) ) );
    }

    if( flags & ConstructPlots ) {
        menu.addentry_desc( ConstructPlots, true, 'c', _( "Construct plots" ),
                            wrap60( _( "Work on any nearby Blueprint: construction zones." ) ) );
    }
    if( flags & MultiFarmPlots ) {
        menu.addentry_desc( MultiFarmPlots, true, 'm', _( "Farm plots" ),
                            wrap60( _( "Till and plant on any nearby farm plots - auto-fetch seeds and tools." ) ) );
    }
    if( flags & Multichoptrees ) {
        menu.addentry_desc( Multichoptrees, true, 'C', _( "Chop trees" ),
                            wrap60( _( "Chop down any trees in the designated zone - auto-fetch tools." ) ) );
    }
    if( flags & Multichopplanks ) {
        menu.addentry_desc( Multichopplanks, true, 'P', _( "Chop planks" ),
                            wrap60( _( "Auto-chop logs in wood loot zones into planks - auto-fetch tools." ) ) );
    }
    if( flags & Multideconvehicle ) {
        menu.addentry_desc( Multideconvehicle, true, 'v', _( "Deconstruct vehicle" ),
                            wrap60( _( "Auto-deconstruct vehicle in designated zone - auto-fetch tools." ) ) );
    }
    if( flags & Multirepairvehicle ) {
        menu.addentry_desc( Multirepairvehicle, true, 'V', _( "Repair vehicle" ),
                            wrap60( _( "Auto-repair vehicle in designated zone - auto-fetch tools." ) ) );
    }
    if( flags & MultiButchery ) {
        menu.addentry_desc( MultiButchery, true, 'B', _( "Butcher corpses" ),
                            wrap60( _( "Auto-butcher anything in corpse loot zones - auto-fetch tools." ) ) );
    }
    if( flags & MultiMining ) {
        menu.addentry_desc( MultiMining, true, 'M', _( "Mine Area" ),
                            wrap60( _( "Auto-mine anything in mining zone - auto-fetch tools." ) ) );
    }
    if( flags & MultiDis ) {
        menu.addentry_desc( MultiDis, true, 'D', _( "Disassemble items" ),
                            wrap60( _( "Auto-disassemble anything in disassembly zone - auto-fetch tools." ) ) );

    }
    if( flags & MultiMopping ) {
        menu.addentry_desc( MultiMopping, true, 'p', _( "Mop area" ), _( "Mop clean the area." ) );
    }

    if( flags & MultiFishing ) {
        menu.addentry_desc( MultiFishing, true, 'F', fp3d_ui::text( "Fish in zone", "区域钓鱼" ),
                            wrap60( fp3d_ui::text(
                                        "Walk to a nearby deep-water fishing zone and fish for one five-hour session.",
                                        "走到附近的深水钓鱼区，进行一轮五小时的钓鱼作业。" ) ) );
    }

    constexpr int supported = MultiFishing | MultiMopping | MultiMining | Multichoptrees | Multichopplanks |
                              MultiFarmPlots | FertilizePlots | MultiButchery | MultiDis | ConstructPlots |
                              Multideconvehicle | Multirepairvehicle | SortLoot | SortLootStatic |
                              SortLootPersonal | UnloadLoot | TidyUp;
    if( live ) {
        // Keep native labels and shortcuts, but never queue a job without a live executor.
        if( !( flags & supported ) ) {
            add_msg( m_info, _( "There is no compatible zone nearby." ) );
            return;
        }
        for( auto &entry : menu.entries ) {
            entry.enabled = entry.enabled && ( entry.retval & supported );
            if( entry.retval & ( SortLootStatic | SortLootPersonal | SortLoot ) ) {
                entry.desc = wrap60( fp3d_ui::text(
                                         "Carry items from unsorted zones to matching zones using free inventory space. Canceling leaves any load in your inventory.",
                                         "使用随身剩余空间，将未分类区域的物品搬到对应区域。中途取消时，已取走的物品留在身上。" ) );
            } else if( entry.retval == UnloadLoot ) {
                entry.desc = wrap60( fp3d_ui::text(
                                         "Move loose solid items from unsealed containers and corpses into the same storage tile.",
                                         "将未封口容器和尸体中的普通固体物品取出，放在原地或原货舱。" ) );
            }
        }
    }
    menu.query();
    flags = menu.ret >= 0 && ( !live || ( menu.ret & supported ) ) ? menu.ret : None;
    if( live && ( flags == SortLootStatic || flags == SortLootPersonal ) ) {
        player_activity sort( ACT_MOVE_LOOT );
        sort.str_values = { flags == SortLootStatic ? "static" : "personal" };
        player_character.assign_activity( sort );
        return;
    }
    bool recache = false;

    switch( flags ) {
        case None:
            add_msg( _( "Never mind." ) );
            break;
        case SortLoot:
            player_character.assign_activity( ACT_MOVE_LOOT );
            break;
        case SortLootStatic:
            //temporarily disable personal zones
            for( const auto &i : mgr.get_zones() ) {
                zone_data &zone = i.get();
                if( zone.get_is_personal() && zone.get_enabled() ) {
                    zone.set_enabled( false );
                    zone.set_temporary_disabled( true );
                    recache = true;
                }
            }
            if( recache ) {
                mgr.cache_data();
            }
            player_character.assign_activity( ACT_MOVE_LOOT );
            break;
        case SortLootPersonal:
            //temporarily disable non personal zones
            for( const auto &i : mgr.get_zones() ) {
                zone_data &zone = i.get();
                if( !zone.get_is_personal() && zone.get_enabled() ) {
                    zone.set_enabled( false );
                    zone.set_temporary_disabled( true );
                    recache = true;
                }
            }
            if( recache ) {
                mgr.cache_data();
            }
            player_character.assign_activity( ACT_MOVE_LOOT );
            break;
        case TidyUp:
            player_character.assign_activity( activity_id( "ACT_TIDY_UP" ) );
            break;
        case UnloadLoot:
            player_character.assign_activity( unload_loot_activity_actor() );
            break;
        case FertilizePlots:
            if( live ) {
                const auto fertilizer = iexamine::choose_fertilizer( player_character, _( "plant" ), false );
                if( !fertilizer.is_empty() && !player_character.activity ) {
                    player_activity job( ACT_FERTILIZE_PLOT );
                    job.str_values = { fertilizer.str() };
                    player_character.assign_activity( job );
                }
            } else {
                player_character.assign_activity( ACT_FERTILIZE_PLOT );
            }
            break;
        case ConstructPlots:
            player_character.assign_activity( ACT_MULTIPLE_CONSTRUCTION );
            break;
        case MultiFarmPlots:
            player_character.assign_activity( ACT_MULTIPLE_FARM );
            break;
        case Multichoptrees:
            player_character.assign_activity( ACT_MULTIPLE_CHOP_TREES );
            break;
        case Multichopplanks:
            player_character.assign_activity( ACT_MULTIPLE_CHOP_PLANKS );
            break;
        case Multideconvehicle:
            player_character.assign_activity( ACT_VEHICLE_DECONSTRUCTION );
            break;
        case Multirepairvehicle:
            player_character.assign_activity( ACT_VEHICLE_REPAIR );
            break;
        case MultiButchery:
            player_character.assign_activity( ACT_MULTIPLE_BUTCHER );
            break;
        case MultiMining:
            player_character.assign_activity( ACT_MULTIPLE_MINE );
            break;
        case MultiDis:
            player_character.assign_activity( ACT_MULTIPLE_DIS );
            break;
        case MultiMopping:
            player_character.assign_activity( ACT_MULTIPLE_MOP );
            break;
        case MultiFishing:
            if( live ) {
                player_character.assign_activity( activity_id( "ACT_MULTIPLE_FISH" ) );
            }
            break;
        default:
            debugmsg( "Unsupported flag" );
            break;
    }
}

static void wear()
{
    avatar &player_character = get_avatar();
    item_location loc = game_menus::inv::wear( player_character );

    if( loc ) {
        player_character.wear( loc );
    } else {
        add_msg( _( "Never mind." ) );
    }
}

static void takeoff()
{
    avatar &player_character = get_avatar();
    item_location loc = game_menus::inv::take_off();

    if( loc ) {
        player_character.takeoff( loc.obtain( player_character ) );
    } else {
        add_msg( _( "Never mind." ) );
    }
}

static void read()
{
    avatar &player_character = get_avatar();
    // Can read items from inventory or within one tile (including in vehicles)
    item_location loc = game_menus::inv::read( player_character );
    if( get_creature_tracker().continuous_projection() ) {
        // Keep the selected source and its reader. A copy of the book cannot
        // be checked for removal or loss of power once the menu closes.
        if( loc && !realtime::modal_input_interrupted() && !player_character.activity ) {
            auto goal = realtime::reading_goal::once;
            if( player_character.can_study_until_level( *loc ) ) {
                uilist choice;
                choice.title = loc->tname();
                choice.addentry( 1, true, '1', realtime::study_label( realtime::reading_goal::next_level ) );
                choice.addentry( 2, true, '2', realtime::study_label( realtime::reading_goal::book_limit ) );
                choice.addentry( 0, true, '0', player_character.has_identified( loc->typeId() ) ?
                                 _( "Read once" ) : fp3d_ui::text( "Skim book", "浏览书籍" ) );
                choice.query();
                if( choice.ret < 0 || realtime::modal_input_interrupted() || !loc ||
                    player_character.activity || player_character.is_dead_state() ) {
                    return;
                }
                goal = choice.ret == 2 ? realtime::reading_goal::book_limit :
                       choice.ret == 1 ? realtime::reading_goal::next_level : realtime::reading_goal::once;
            }
            realtime::start_reading( player_character, loc, loc.is_efile() ? loc.parent_item() : item_location(), goal );
        }
        return;
    }

    if( loc ) {
        item the_book = *loc.get_item();
        if( avatar_action::check_stealing( get_player_character(), the_book ) ) {
            item_location parent_loc = loc.parent_item();
            if( loc->type->can_use( "learn_spell" ) ) {
                the_book.get_use( "learn_spell" )->call( &player_character, the_book, player_character.pos_bub() );
            } else if( loc.is_efile() ) {
                // obtain e-storage device if not allowed to use remotely
                if( !parent_loc->has_flag( json_flag_ALLOWS_REMOTE_USE ) ) {
                    parent_loc = parent_loc.obtain( player_character );
                    item *newit = parent_loc->get_item_with( [&]( const item & it ) {
                        return it.typeId() == the_book.typeId();
                    } );
                    loc = item_location( parent_loc, &*newit );
                }
                player_character.read( loc, parent_loc );
            } else {
                if( ( parent_loc && parent_loc->has_flag( json_flag_NO_UNLOAD ) ) || loc.is_efile() ) {
                    debugmsg( "tried to get an item you shouldn't obtain." );
                }
                loc = loc.obtain( player_character );
                player_character.read( loc );
            }
        }
    } else {
        add_msg( _( "Never mind." ) );
    }
}

// Perform a reach attack
static void reach_attack( avatar &you )
{
    g->temp_exit_fullscreen();

    target_handler::trajectory traj;
    if( you.get_wielded_item() ) {
        traj = target_handler::mode_reach( you, you.get_wielded_item() );
    } else {
        traj = target_handler::mode_unarmed_reach( you );
    }

    if( !traj.empty() ) {
#if defined(TILES) && defined(ENABLE_FP3D)
        const int before = you.get_moves();
#endif
        you.reach_attack( traj.back() );
#if defined(TILES) && defined(ENABLE_FP3D)
        if( you.get_moves() < before && fp3d_compositor::view_3d() && !fp3d_compositor::overhead() ) {
            modern_reach::play_thrust();
        }
#endif
    }
    g->reenter_fullscreen();
}

static void fire( const std::optional<tripoint_abs_ms> &initial_target = std::nullopt )
{
    avatar &you = get_avatar();
    map &here = get_map();

    if( you.has_flag( json_flag_CANNOT_ATTACK ) ) {
        add_msg( m_info, _( "You are incapable of attacking!" ) );
        return;
    }

    if( !you.try_break_relax_gas( _( "Your willpower asserts itself, and so do you!" ),
                                  _( "You're too pacified to strike anything…" ) ) ) {
        return;
    }

    const item_location weapon = you.get_wielded_item();
    // try reach weapon
    if( weapon && !weapon->is_gun() && weapon->current_reach_range( you ) > 1 ) {
        reach_attack( you );
        return;
    }
    if( !weapon &&
        static_cast<int>( you.calculate_by_enchantment( 1,
                          enchant_vals::mod::MELEE_RANGE_MODIFIER ) ) > 1 ) {
        reach_attack( you );
        return;
    }
    if( you.has_trait( trait_BRAWLER ) ) {
        add_msg( m_bad, _( "You refuse to use ranged weapons." ) );
        return;
    }
    if( you.has_trait( trait_GUNSHY ) && weapon && weapon->is_firearm() ) {
        add_msg( m_bad, _( "You refuse to use firearms." ) );
        return;
    }
    // try firing gun
    if( weapon && weapon->is_gun() && !weapon->gun_current_mode().melee() ) {
        avatar_action::fire_wielded_weapon( you, initial_target );
        return;
    }
    // try firing turrets
    if( const optional_vpart_position ovp = here.veh_at( you.pos_abs() ) ) {
        if( turret_data turret_here = ovp->vehicle().turret_query( you.pos_abs() ) ) {
            if( avatar_action::fire_turret_manual( you, here, turret_here ) ) {
                return;
            }
        } else if( ovp.part_with_feature( VPFLAG_CONTROLS, true ) ) {
            if( ovp->vehicle().turrets_aim_and_fire_all_manual() ) {
                return;
            }
        }
    }
    // offer to draw a gun from worn holster
    std::vector<std::string> options;
    std::vector<std::function<void()>> actions;
    you.worn.fire_options( you, options, actions );
    if( !options.empty() ) {
        int sel = uilist( _( "Draw what?" ), options );
        if( sel >= 0 ) {
            actions[sel]();
            return;
        }
    }
}

static void open_movement_mode_menu()
{
    avatar &player_character = get_avatar();
    const std::vector<move_mode_id> &modes = move_modes_by_speed();
    const int cycle = 1027;
    uilist as_m;

    as_m.text = _( "Change to which movement mode?" );

    for( size_t i = 0; i < modes.size(); ++i ) {
        const move_mode_id &curr = modes[i];
        as_m.entries.emplace_back( static_cast<int>( i ), player_character.can_switch_to( curr ),
                                   curr->letter(),
                                   curr->name() );
    }
    as_m.entries.emplace_back( cycle,
                               player_character.can_switch_to( player_character.current_movement_mode()->cycle() ),
                               hotkey_for_action( ACTION_OPEN_MOVEMENT, /*maximum_modifier_count=*/1 ),
                               _( "Cycle move mode" ) );
    // This should select the middle move mode
    as_m.selected = std::floor( modes.size() / 2 );
    as_m.query();

    if( as_m.ret != UILIST_CANCEL ) {
        if( as_m.ret == cycle ) {
            player_character.cycle_move_mode();
        } else {
            player_character.set_movement_mode( modes[as_m.ret] );
        }
    }
}

static void cast_spell( bool recast_spell = false )
{
    Character &player_character = get_player_character();
    player_character.magic->clear_opens_spellbook_data();
    get_event_bus().send<event_type::opens_spellbook>( player_character.getID() ); // trigger EoC
    player_character.magic->evaluate_opens_spellbook_data();
    std::vector<spell_id> spells = player_character.magic->spells();

    if( player_character.has_flag( json_flag_CANNOT_ATTACK ) ) {
        add_msg( game_message_params{ m_bad, gmf_bypass_cooldown },
                 _( "You cannot cast spells at this moment." ) );
        return;
    }
    if( spells.empty() ) {
        add_msg( game_message_params{ m_bad, gmf_bypass_cooldown },
                 _( "You don't know any spells to cast." ) );
        return;
    }

    std::map<magic_type_id, bool> success_tracker = {};
    for( const spell_id &sp : spells ) {
        spell &temp_spell = player_character.magic->get_spell( sp );
        temp_spell.can_cast( player_character, success_tracker );
    }

    for( auto const& [m_type, any_success] : success_tracker ) {
        if( !any_success && m_type->cannot_cast_message.has_value() ) {
            add_msg( game_message_params{ m_bad, gmf_bypass_cooldown },
                     m_type->cannot_cast_message.value() );
        }
    }

    const bool live = get_creature_tracker().continuous_projection();
    if( live && recast_spell && !player_character.magic->knows_spell( player_character.magic->last_spell ) ) {
        add_msg( m_info, _( "Cast a spell first" ) );
        return;
    }
    if( recast_spell && player_character.magic->last_spell.is_null() ) {
        popup( _( "Cast a spell first" ) );
        return;
    }

    spell &sp = recast_spell
                ? player_character.magic->get_spell( player_character.magic->last_spell )
                : player_character.magic->select_spell( player_character );
    // if no spell was selected
    if( sp.id().is_null() ) {
        return;
    }
    if( live && ( realtime::modal_input_interrupted() || player_character.activity ||
                   !sp.can_cast( player_character ) ) ) {
        return;
    }
    player_character.magic->last_spell = sp.id();
    player_character.cast_spell( sp, false, std::nullopt );
}

// returns true if the spell was assigned
bool Character::cast_spell( spell &sp, bool fake_spell,
                            const std::optional<tripoint_bub_ms> &target = std::nullopt )
{
    if( is_armed() && !sp.no_hands() && !has_flag( json_flag_SUBTLE_SPELL ) &&
        !get_wielded_item()->has_flag( flag_MAGIC_FOCUS ) && !sp.check_if_component_in_hand( *this ) ) {
        add_msg( game_message_params{ m_bad, gmf_bypass_cooldown },
                 _( "You need your hands free to cast this spell!" ) );
        return false;
    }

    if( !magic->has_enough_energy( *this, sp ) ) {
        add_msg( game_message_params{ m_bad, gmf_bypass_cooldown },
                 _( "You don't have enough %s to cast the spell." ),
                 sp.energy_string() );
        return false;
    }

    if( !sp.no_hands() && !has_flag( json_flag_SUBTLE_SPELL ) &&
        has_effect( effect_stunned ) ) {
        add_msg( game_message_params{ m_bad, gmf_bypass_cooldown },
                 _( "You can't focus enough to cast spell." ) );
        return false;
    }

    if( sp.energy_source() == magic_energy_type::hp && !has_quality( qual_CUT ) ) {
        add_msg( game_message_params{ m_bad, gmf_bypass_cooldown },
                 _( "You cannot cast Blood Magic without a cutting implement." ) );
        return false;
    }

    player_activity spell_act( ACT_SPELLCASTING, sp.casting_time( *this ) );
    // [0] this is used as a spell level override for items casting spells
    if( fake_spell ) {
        spell_act.values.emplace_back( sp.get_level() );
    } else {
        spell_act.values.emplace_back( -1 );
    }
    // [1] if this value is 1, the spell never fails
    spell_act.values.emplace_back( 0 );
    // [2] this value overrides the mana cost if set to 0
    spell_act.values.emplace_back( 1 );
    spell_act.name = sp.id().c_str();
    if( magic->casting_ignore ) {
        const std::vector<distraction_type> ignored_distractions = {
            distraction_type::noise,
            distraction_type::pain,
            distraction_type::attacked,
            distraction_type::hostile_spotted_near,
            distraction_type::hostile_spotted_far,
            distraction_type::talked_to,
            distraction_type::asthma,
            distraction_type::motion_alarm,
            distraction_type::weather_change,
            distraction_type::mutation
        };
        for( const distraction_type ignored : ignored_distractions ) {
            spell_act.ignore_distraction( ignored );
        }
    }
    if( target ) {
        spell_act.coords.emplace_back( get_map().get_abs( *target ) );
    }
    if( is_avatar() && get_creature_tracker().continuous_projection() ) {
        return realtime::start_spell_cast( *this, std::move( spell_act ) );
    }
    assign_activity( spell_act );
    return true;
}

// this is here because it shares some things in common with cast_spell
bool bionic::activate_spell( Character &caster ) const
{
    if( !caster.is_avatar() || !id->spell_on_activate ) {
        // the return value tells us if the spell fails. if it has no spell it can't fail
        return true;
    }
    spell sp = id->spell_on_activate->get_spell( caster );
    return caster.cast_spell( sp, true );
}

void game::open_consume_item_menu()
{
    uilist as_m;

    as_m.text = _( "What do you want to consume?" );

    as_m.entries.emplace_back( 0, true, 'f', _( "Food" ) );
    as_m.entries.emplace_back( 1, true, 'd', _( "Drink" ) );
    as_m.entries.emplace_back( 2, true, 'm', _( "Medication" ) );
    as_m.query();

    avatar &player_character = get_avatar();
    switch( as_m.ret ) {
        case 0: {
            item_location loc = game_menus::inv::consume_food();
            avatar_action::eat( player_character, loc );
            break;
        }
        case 1: {
            item_location loc = game_menus::inv::consume_drink();
            avatar_action::eat( player_character, loc );
            break;
        }
        case 2:
            avatar_action::eat_or_use( player_character, game_menus::inv::consume_meds() );
            break;
        default:
            break;
    }
}

static void handle_debug_mode()
{
    auto debug_mode_setup = []( uilist_entry & entry ) -> void {
        entry.txt = string_format( _( "Debug Mode (%1$s)" ), debug_mode ? _( "ON" ) : _( "OFF" ) );
        entry.text_color = debug_mode ? c_green : c_light_gray;
    };

    // returns if entry became active
    auto debugmode_entry_setup = []( uilist_entry & entry, bool active ) -> void {
        if( active )
        {
            entry.extratxt.txt = entry.hotkey->short_description() + " " + _( "A" );
            entry.extratxt.color = c_white_green;
            entry.text_color = c_green;
        } else
        {
            entry.extratxt.txt = entry.hotkey->short_description() + " ";
            entry.extratxt.color = c_unset;
            entry.text_color = c_light_gray;
        }
    };

    static bool first_time = true;
    if( first_time ) {
        first_time = false;
        debugmode::enabled_filters.clear();
        for( int i = 0; i < debugmode::DF_LAST; ++i ) {
            debugmode::enabled_filters.emplace( static_cast<debugmode::debug_filter>( i ) );
        }
    }

    input_context ctxt( "DEFAULTMODE" );
    ctxt.register_action( "debug_mode" );

    uilist dbmenu;
    dbmenu.allow_anykey = true;
    dbmenu.title = _( "Debug Mode Filters" );
    dbmenu.text = string_format( _( "Press [%1$s] to quickly toggle debug mode." ),
                                 ctxt.get_desc( "debug_mode" ) );

    dbmenu.entries.reserve( 1 + debugmode::DF_LAST );

    dbmenu.addentry( 0, true, 'd', " " );
    debug_mode_setup( dbmenu.entries[0] );

    dbmenu.addentry( 1, true, 't', _( "Toggle all filters" ) );
    bool toggle_value = true;
    const hotkey_queue &hotkeys = hotkey_queue::alpha_digits();
    input_event assigned_hotkey = ctxt.first_unassigned_hotkey( hotkeys );
    int reserved_character_d = 'd';
    int reserved_character_t = 't';

    for( int i = 0; i < debugmode::DF_LAST; ++i ) {
        uilist_entry entry( i + 2, true, assigned_hotkey,
                            "  " + debugmode::filter_name( static_cast<debugmode::debug_filter>( i ) ) );
        assigned_hotkey = ctxt.next_unassigned_hotkey( hotkeys, assigned_hotkey );
        // Skip d and t, special cased
        if( assigned_hotkey.sequence.front() == reserved_character_d ||
            assigned_hotkey.sequence.front() == reserved_character_t ) {
            assigned_hotkey = hotkeys.next( assigned_hotkey );
        }

        entry.extratxt.left = 1;

        const bool active = debugmode::enabled_filters.count( static_cast<debugmode::debug_filter>
                            ( i ) ) == 1;

        if( toggle_value && active ) {
            toggle_value = false;
        }

        debugmode_entry_setup( entry, active );
        dbmenu.entries.push_back( entry );
    }

    do {
        dbmenu.query();
        if( ctxt.input_to_action( dbmenu.ret_evt ) == "debug_mode" ) {
            debug_mode = !debug_mode;
            if( debug_mode ) {
                add_msg( m_info, _( "Debug mode ON!" ) );
            } else {
                add_msg( m_info, _( "Debug mode OFF!" ) );
            }
            break;
        }

        if( dbmenu.ret == 0 ) {
            debug_mode = !debug_mode;
            debug_mode_setup( dbmenu.entries[0] );

        } else if( dbmenu.ret == 1 ) {
            debugmode::enabled_filters.clear();

            for( int i = 0; i < debugmode::DF_LAST; ++i ) {
                debugmode_entry_setup( dbmenu.entries[i + 2], toggle_value );

                if( toggle_value ) {
                    debugmode::enabled_filters.emplace( static_cast<debugmode::debug_filter>( i ) );
                }
            }

            toggle_value = !toggle_value;

        } else if( dbmenu.ret > 1 ) {
            uilist_entry &entry = dbmenu.entries[dbmenu.ret];

            const auto filter_iter = debugmode::enabled_filters.find( static_cast<debugmode::debug_filter>
                                     ( dbmenu.ret - 2 ) );

            const bool active = filter_iter != debugmode::enabled_filters.end();

            debugmode_entry_setup( entry, !active );

            if( active ) {
                debugmode::enabled_filters.erase( filter_iter );
            } else {
                debugmode::enabled_filters.emplace(
                    static_cast<debugmode::debug_filter>( dbmenu.ret - 2 ) );
            }
        }
    } while( dbmenu.ret != UILIST_CANCEL );
}

#if defined(TILES) && defined(ENABLE_FP3D)
static bool fp3d_controller_menu_camera()
{
    return fp3d_compositor::view_3d() && !fp3d_compositor::overhead() &&
           fp3d_compositor::controls() == fp3d_input::mode::first_person_3d &&
           fp3d_compositor::survival_menu_available();
}

static bool fp3d_controller_tile( const map &here, const tripoint_bub_ms &p )
{
    const auto vp = here.veh_at( p );
    return vp && !vp->vehicle().is_appliance() &&
           ( vp.avail_part_with_feature( "CONTROLS" ) ||
             vp.avail_part_with_feature( "CTRL_ELECTRONIC" ) );
}

// All three entry points use the same native item callbacks and permission checks.
static void show_fp3d_vehicle_menu( vehicle &car, map &here, const tripoint_bub_ms &pos,
                                   bool driving, bool with_pickup = false,
                                   const std::function<void()> &start_driving = {} )
{
    veh_menu menu( car, _( "载具设备" ) );
    int page = 0;
    do {
        const auto vp = here.veh_at( pos );
        if( !vp || &vp->vehicle() != &car ) {
            break;
        }
        menu.reset();
        if( start_driving ) {
            menu.add( _( "Drive" ) ).on_submit( start_driving );
        }
        car.build_interact_menu( menu, &here, pos, with_pickup );
        if( driving ) {
            menu.add( _( "提高巡航目标速度" ) ).on_submit( []() { pldrive( tripoint_rel_ms::north ); } );
            menu.add( _( "降低巡航目标速度" ) ).on_submit( []() { pldrive( tripoint_rel_ms::south ); } );
        }
    } while( menu.query_radial( page ) );
}

static bool stop_from_vehicle_status( avatar &player_character, map &here, vehicle &car,
                                      const tripoint_bub_ms &station )
{
    // Reuse the original Stop driving / Let go of controls callbacks
    // instead of reopening the native vehicle interaction menu.
    if( !player_character.controlling_vehicle ||
        !car.player_in_control( here, player_character ) ||
        fp3d_input::vehicle_controls_at( player_character, here ) != &car ) {
        return false;
    }
    veh_menu stop_menu( car, _( "停止驾驶" ) );
    car.build_interact_menu( stop_menu, &here, station, false );
    const auto items = stop_menu.get_items();
    const veh_menu_item *selected = nullptr;
    for( const auto &entry : items ) {
        if( !entry._enabled || !entry._on_submit ||
            ( entry._check_locked && car.is_locked ) || entry._check_theft ) {
            continue;
        }
        if( entry._hotkey_action == "TOGGLE_ENGINE" && entry._text == _( "Stop driving" ) ) {
            selected = &entry;
            break;
        }
        if( entry._hotkey_action == "RELEASE_CONTROLS" ) {
            selected = &entry;
        }
    }
    if( !selected ) { return false; }
    selected->_on_submit();
    car.refresh();
    here.invalidate_visibility_cache();
    here.invalidate_map_cache( here.get_abs_sub().z() );
    g->invalidate_main_ui_adaptor();
    return true;
}

fp3d_interaction::vehicle_panel_target::vehicle_panel_target( const avatar &you, map &here,
        const tripoint_bub_ms &tile, bool follow ) :
    origin( here.get_abs( tile ) ), follow_seat( follow )
{
    const auto vp = here.veh_at( tile );
    // The rider's continuous offset can project to a neighbouring map tile.
    vehicle *selected = follow_seat ? fp3d_input::vehicle_controls_at( you, here ) :
                        vp ? &vp->vehicle() : nullptr;
    if( !selected || selected->is_appliance() ) {
        return;
    }
    vehicle &car = *selected;
    parts = car.part_count();
    if( follow_seat && you.in_vehicle ) {
        seat = realtime::passenger_seat( car, you );
        if( !realtime::ensure_part_identity( car, seat ) ) {
            return;
        }
        mount = car.part( seat ).mount;
        seat_id = car.part( seat ).realtime_part_id;
    } else if( vp && &vp->vehicle() == selected ) {
        mount = vp->mount_pos();
    } else {
        return;
    }
    control = car.avail_part_with_feature( mount, "CONTROLS" );
    if( control < 0 ) {
        control = car.avail_part_with_feature( mount, follow ? "CONTROL_ANIMAL" : "CTRL_ELECTRONIC" );
    }
    if( realtime::ensure_part_identity( car, control ) ) {
        control_id = car.part( control ).realtime_part_id;
        chassis = car.get_safe_reference();
    }
}

tripoint_bub_ms fp3d_interaction::vehicle_panel_target::position( const avatar &you,
        const map &here ) const
{
    if( follow_seat && seat >= 0 && chassis && chassis->part_count() == parts ) {
        return chassis->bub_part_pos( here, control );
    }
    return follow_seat ? you.pos_bub( here ) : here.get_bub( origin );
}

vehicle *fp3d_interaction::vehicle_panel_target::resolve( const avatar &you, map &here ) const
{
    if( !chassis || chassis->part_count() != parts || you.is_dead_state() || you.is_mounted() ||
        realtime::modal_input_interrupted() ) {
        return nullptr;
    }
    const auto tile = position( you, here );
    if( !here.inbounds( tile ) || tile.z() != you.posz() ||
        square_dist( tile, you.pos_bub( here ) ) > 1 ) {
        return nullptr;
    }
    const auto vp = here.veh_at( tile );
    // The tile cache holds just one mount, even when two parts of a
    // diagonal vehicle occupy it. A seated panel is bound to both part IDs
    // below. External panels must still match the exact selected mount.
    const bool seated = follow_seat && seat >= 0 && get_creature_tracker().continuous_projection();
    if( !vp || &vp->vehicle() != chassis.get() || ( !seated && vp->mount_pos() != mount ) ) {
        return nullptr;
    }
    vehicle &car = vp->vehicle();
    const auto &panel = car.part( control );
    if( panel.removed || panel.mount != mount || panel.realtime_part_id != control_id ||
        !panel.is_available() ) {
        return nullptr;
    }
    if( follow_seat ) {
        if( fp3d_input::vehicle_controls_at( you, here ) != &car || you.in_vehicle != ( seat >= 0 ) ||
            ( seat >= 0 && ( realtime::passenger_seat( car, you ) != seat ||
                             car.part( seat ).mount != mount || car.part( seat ).realtime_part_id != seat_id ) ) ) {
            return nullptr;
        }
    } else if( !fp3d_controller_tile( here, tile ) || realtime::vehicle_in_motion( car ) ||
               car.vertical_velocity != 0 || ( tile != you.pos_bub( here ) && !you.sees( here, tile ) ) ) {
        return nullptr;
    }
    return &car;
}

std::vector<fp3d_interaction::vehicle_panel_target> fp3d_interaction::vehicle_panels(
    const avatar &you, map &here )
{
    std::vector<vehicle_panel_target> targets;
    if( you.is_dead_state() || you.in_sleep_state() || you.is_mounted() ) {
        return targets;
    }
    const auto origin = you.pos_bub( here );
    if( you.in_vehicle ) {
        vehicle_panel_target station( you, here, origin, true );
        if( station.resolve( you, here ) ) {
            targets.push_back( station );
            return targets;
        }
    }
    // Do not bind a projected passenger to another car or to an unrelated
    // dashboard while the occupied vehicle is moving.
    vehicle *aboard = you.in_vehicle ? realtime::passenger_vehicle( here, you ) : nullptr;
    if( you.in_vehicle && ( !aboard || realtime::vehicle_in_motion( *aboard ) ) ) {
        return targets;
    }
    for( const auto &tile : here.points_in_radius( origin, 1, 0 ) ) {
        if( !here.inbounds( tile ) || !fp3d_controller_tile( here, tile ) ||
            ( tile != origin && !you.sees( here, tile ) ) ) {
            continue;
        }
        vehicle_panel_target panel( you, here, tile, false );
        vehicle *car = panel.resolve( you, here );
        if( car && ( !aboard || car == aboard ) ) {
            targets.push_back( panel );
        }
    }
    return targets;
}

std::optional<fp3d_interaction::vehicle_panel_target> fp3d_interaction::choose_vehicle_panel(
    const avatar &you, map &here, const std::vector<vehicle_panel_target> &targets )
{
    const auto origin = you.pos_bub( here );
    const auto valid = [&] {
        return !you.activity && !you.in_sleep_state() &&
               std::all_of( targets.begin(), targets.end(), [&]( const auto &panel ) {
            return panel.resolve( you, here ) != nullptr;
        } );
    };
    if( targets.empty() || !valid() ) {
        add_msg( m_info, _( "No vehicle controls found." ) );
        return std::nullopt;
    }
    if( targets.size() == 1 ) {
        return targets.front();
    }
    realtime::scoped_menu_target guard( valid );
    uilist stations;
    stations.title = _( "Control vehicle where?" );
    for( size_t i = 0; i < targets.size(); ++i ) {
        const auto tile = targets[i].position( you, here );
        const auto direction = tile == origin ? _( "Here" ) : direction_name( direction_from( origin, tile ) );
        const vehicle *car = targets[i].resolve( you, here );
        if( !car ) {
            return std::nullopt;
        }
        stations.addentry( static_cast<int>( i ), true, MENU_AUTOASSIGN,
                           string_format( "%s (%s)", car->name, direction ) );
    }
    stations.query();
    if( stations.ret < 0 || static_cast<size_t>( stations.ret ) >= targets.size() || !valid() ) {
        return std::nullopt;
    }
    return targets[stations.ret];
}

bool fp3d_interaction::vehicle_panel_target::can_start_driving( const avatar &you, map &here ) const
{
    if( !follow_seat || seat < 0 || you.controlling_vehicle || you.activity ) {
        return false;
    }
    vehicle *car = resolve( you, here );
    return car && car->avail_part_with_feature( mount, "CONTROLS" ) == control &&
           realtime::can_take_vehicle_controls( you, here, *car );
}

bool fp3d_interaction::vehicle_panel_target::stop_driving( avatar &you, map &here ) const
{
    vehicle *car = resolve( you, here );
    if( !car || !follow_seat || seat < 0 || &you != &get_avatar() ||
        realtime::driven_vehicle( here, you ) != car ) {
        return false;
    }
    // While coasting or hovering, release just the station as on the peer HUD.
    // The native "Stop driving" callback also kills the engine mid-manoeuvre.
    if( get_creature_tracker().continuous_projection() &&
        ( car->is_flying_in_air() || realtime::vehicle_in_motion( *car ) ) ) {
        return realtime::interact_with_vehicle_controls( you, here, you.pos_abs() );
    }
    // Stopping from the status window must never run the E-key exit action.
    return stop_from_vehicle_status( you, here, *car, position( you, here ) );
}

static void run_local_vehicle_popup( cataimgui::window &popup, const std::function<bool()> &refresh )
{
    fp3d_input::world_gestures().cancel();
    fp3d_compositor::set_vehicle_status_popup( true );
    fp3d_compositor::set_input_context( "FP3D_WHEEL" );
    auto &io = ImGui::GetIO();
    const bool no_mouse = io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    on_out_of_scope restore( [&]() {
        if( no_mouse ) { io.ConfigFlags |= ImGuiConfigFlags_NoMouse; }
        fp3d_input::world_gestures().cancel();
        fp3d_compositor::set_vehicle_status_popup( false );
        fp3d_compositor::set_input_context( "DEFAULTMODE" );
        if( g ) { g->invalidate_main_ui_adaptor(); }
    } );
    input_context ctxt( "FP3D_WHEEL", keyboard_mode::keycode );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "ANY_INPUT" );
    while( popup.get_is_open() && fp3d_compositor::survival_menu_available() ) {
        if( !refresh() ) {
            return;
        }
        ui_manager::redraw();
        if( !popup.get_is_open() ) { break; }
        if( ctxt.handle_input( 16 ) == "QUIT" ) { break; }
    }
}

class local_vehicle_status_window : public fp3d_vehicle_status_window
{
    public:
        using fp3d_vehicle_status_window::fp3d_vehicle_status_window;
        fp3d_vehicle_popup_choice run( const std::function<bool( fp3d_hud::vehicle_view &,
                                       bool & )> &refresh = {} ) {
            run_local_vehicle_popup( *this, [&] { return !refresh || refresh( info, can_control ); } );
            return result;
        }
};

bool fp3d_interaction::navigating( const avatar &you )
{
    return you.activity.id().str() == "ACT_AUTODRIVE" && you.activity.get_str_value( 0 ) == "realtime_drive";
}

bool fp3d_interaction::show_live_vehicle_menu( avatar &you, map &here,
        const tripoint_bub_ms &position, bool show_status, bool follow_seat )
{
    if( !follow_seat && !fp3d_controller_tile( here, position ) ) {
        return false;
    }
    vehicle_panel_target( you, here, position, follow_seat ).show( you, here, show_status );
    return true;
}

bool fp3d_interaction::vehicle_panel_target::apply_driving_action( avatar &you, map &here,
        driving_action action ) const
{
    if( action == driving_action::take_control ) {
        return can_start_driving( you, here ) &&
               realtime::interact_with_vehicle_controls( you, here, you.pos_abs() );
    }
    vehicle *car = resolve( you, here );
    if( !car || !follow_seat || seat < 0 || car->avail_part_with_feature( mount, "CONTROLS" ) != control ) {
        return false;
    }
    switch( action ) {
        case driving_action::ascend:
        case driving_action::descend:
            return realtime::change_altitude( you, here, *car, action == driving_action::ascend ? 1 : -1 );
        case driving_action::cruise_up:
            return realtime::change_cruise( you, here, *car, realtime::cruise_change::increase );
        case driving_action::cruise_down:
            return realtime::change_cruise( you, here, *car, realtime::cruise_change::decrease );
        case driving_action::cancel_cruise:
            return realtime::change_cruise( you, here, *car, realtime::cruise_change::cancel );
        default:
            return false;
    }
}

bool fp3d_interaction::vehicle_panel_target::build_device_menu(
    avatar &you, map &here, bool allow_driving, veh_menu &menu, driving_action &result ) const
{
    vehicle *car = resolve( you, here );
    if( !car ) {
        return false;
    }
    menu.reset();
    const auto request = [&]( const char *label, driving_action action ) {
        menu.add( label ).skip_theft_check().on_submit( [&result, action] { result = action; } );
    };
    if( allow_driving && can_start_driving( you, here ) ) {
        request( fp3d_ui::text( "Drive", "驾驶" ), driving_action::take_control );
    }
    const bool driving = allow_driving && follow_seat && seat >= 0 &&
                         realtime::driven_vehicle( here, you ) == car &&
                         car->avail_part_with_feature( mount, "CONTROLS" ) == control;
    const bool powered = driving && car->engine_on && !car->skidding && !car->is_towed();
    const bool on_route = navigating( you );
    if( on_route && !driving ) {
        return false;
    }
    // The wheel paginates in insertion order. Keep altitude controls ahead of all equipment.
    if( powered && !car->rotors.empty() ) {
        request( fp3d_ui::text( "Take off / ascend", "起飞 / 上升" ), driving_action::ascend );
        if( car->is_flying_in_air() ) {
            request( fp3d_ui::text( "Descend / land", "下降 / 着陆" ), driving_action::descend );
        }
    }
    if( driving && !car->is_flying_in_air() ) {
        if( on_route ) {
            request( fp3d_ui::text( "Cancel autodrive", "取消自动驾驶" ), driving_action::stop_navigation );
        } else {
            request( fp3d_ui::text( "Autodrive", "自动驾驶" ), driving_action::navigate );
        }
        request( fp3d_ui::text( "Speed limit", "自动驾驶限速" ), driving_action::speed_limit );
    }
    if( follow_seat && you.in_vehicle ) {
        menu.add( fp3d_quick_menu::auto_attack_entry().label ).skip_locked_check().skip_theft_check()
        .on_submit( [] {
            add_msg( m_info, "%s", fp3d_quick_menu::toggle_auto_attack() );
        } );
    }
    if( on_route ) {
        return !car->is_flying_in_air();
    }
    car->build_interact_menu( menu, &here, position( you, here ), false );
    if( driving ) {
        if( powered ) {
            request( fp3d_ui::text( "Increase cruise speed", "提高巡航目标速度" ), driving_action::cruise_up );
            request( fp3d_ui::text( "Decrease cruise speed", "降低巡航目标速度" ), driving_action::cruise_down );
        }
        if( car->realtime_cruise_controls ) {
            request( fp3d_ui::text( "Cancel cruise", "取消巡航" ), driving_action::cancel_cruise );
        }
    }
    return true;
}

fp3d_interaction::driving_action fp3d_interaction::vehicle_panel_target::show(
    avatar &you, map &here, bool show_status, bool allow_driving ) const
{
    const auto reachable = [&] {
        return resolve( you, here ) != nullptr;
    };
    realtime::scoped_menu_target guard( reachable );
    if( show_status ) {
        using clock = std::chrono::steady_clock;
        auto next_refresh = clock::time_point::min();
        local_vehicle_status_window popup( {}, false );
        const auto choice = popup.run( [&]( fp3d_hud::vehicle_view &info, bool &can_control ) {
            vehicle *car = resolve( you, here );
            if( !car ) {
                return false;
            }
            const auto now = clock::now();
            const bool driving = follow_seat && you.in_vehicle && you.controlling_vehicle &&
                                 car->player_in_control( here, you );
            // Fuel and damage summaries walk the parts list. Refresh at 10 Hz
            // while keeping permission changes and invalidation immediate.
            const bool enabled = driving || ( allow_driving && can_start_driving( you, here ) );
            if( now >= next_refresh || can_control != enabled || info.controlling != driving ) {
                info = fp3d_hud::vehicle_status( you, here, *car );
                next_refresh = now + std::chrono::milliseconds( 100 );
            }
            can_control = enabled;
            return true;
        } );
        if( choice == fp3d_vehicle_popup_choice::control ) {
            return allow_driving && can_start_driving( you, here ) ?
                   driving_action::take_control : driving_action::none;
        }
        if( choice == fp3d_vehicle_popup_choice::stop_driving ) {
            stop_driving( you, here );
            return driving_action::none;
        }
        if( choice == fp3d_vehicle_popup_choice::ascend || choice == fp3d_vehicle_popup_choice::descend ) {
            return choice == fp3d_vehicle_popup_choice::ascend ? driving_action::ascend : driving_action::descend;
        }
        if( choice != fp3d_vehicle_popup_choice::devices ) {
            return driving_action::none;
        }
    }
    driving_action result = driving_action::none;
    if( vehicle *car = resolve( you, here ) ) {
        veh_menu menu( *car, fp3d_ui::text( "Vehicle Devices", "载具设备" ) );
        const auto rebuild = [&] {
            return build_device_menu( you, here, allow_driving, menu, result );
        };
        int page = 0;
        while( rebuild() && menu.query_radial( page, rebuild ) ) {
        }
    }
    if( result == driving_action::speed_limit ) {
        fp3d_autodrive_speed_window popup( realtime::autodrive_kmh( you ) );
        run_local_vehicle_popup( popup, reachable );
        if( popup.confirmed ) {
            const vehicle *car = resolve( you, here );
            if( car && !car->is_flying_in_air() ) {
                realtime::set_autodrive_kmh( here, you, car->realtime_entity_id, popup.kmh );
            }
        }
        return driving_action::none;
    }
    return result;
}
#endif

static bool has_vehicle_control( avatar &player_character )
{
    map &here = get_map();

    if( player_character.is_dead_state() ) {
        return false;
    }
#if defined(ENABLE_FP3D)
    if( fp3d_compositor::controls() != fp3d_input::mode::original_2d ) {
        return fp3d_input::vehicle_controls();
    }
#endif
    const optional_vpart_position vp = here.veh_at( player_character.pos_bub() );
    if( vp && vp->vehicle().player_in_control( here, player_character ) ) {
        return true;
    }
    return g->remoteveh() != nullptr;
}

static void do_deathcam_action( const action_id &act, avatar &player_character )
{
    switch( act ) {
        case ACTION_TOGGLE_MAP_MEMORY:
            player_character.toggle_map_memory();
            break;

        case ACTION_CENTER:
            player_character.view_offset.x() = g->driving_view_offset.x();
            player_character.view_offset.y() = g->driving_view_offset.y();
            player_character.view_offset.z() = 0;
            break;

        case ACTION_SHIFT_N:
        case ACTION_SHIFT_NE:
        case ACTION_SHIFT_E:
        case ACTION_SHIFT_SE:
        case ACTION_SHIFT_S:
        case ACTION_SHIFT_SW:
        case ACTION_SHIFT_W:
        case ACTION_SHIFT_NW: {
            static const std::map<action_id, std::pair<point, point>> shift_delta = {
                { ACTION_SHIFT_N, { point::north, point::north_east } },
                { ACTION_SHIFT_NE, { point::north_east, point::east } },
                { ACTION_SHIFT_E, { point::east, point::south_east } },
                { ACTION_SHIFT_SE, { point::south_east, point::south } },
                { ACTION_SHIFT_S, { point::south, point::south_west } },
                { ACTION_SHIFT_SW, { point::south_west, point::west } },
                { ACTION_SHIFT_W, { point::west, point::north_west } },
                { ACTION_SHIFT_NW, { point::north_west, point::north } },
            };
            int soffset = get_option<int>( "MOVE_VIEW_OFFSET" );
            player_character.view_offset += g->is_tileset_isometric()
                                            ? shift_delta.at( act ).second * soffset
                                            : shift_delta.at( act ).first * soffset;
        }
        break;

        case ACTION_LOOK:
            g->look_around();
            break;

        case ACTION_KEYBINDINGS: // already handled by input context
        default:
            break;
    }
}

static std::map<action_id, std::string> get_actions_disabled_in_shell()
{
    return std::map<action_id, std::string> {
        { ACTION_OPEN,               _( "You can't open things while you're in your shell." ) },
        { ACTION_CLOSE,              _( "You can't close things while you're in your shell." ) },
        { ACTION_SMASH,              _( "You can't smash things while you're in your shell." ) },
        { ACTION_EXAMINE,            _( "You can't examine your surroundings while you're in your shell." ) },
        { ACTION_EXAMINE_AND_PICKUP, _( "You can't examine your surroundings while you're in your shell." ) },
        { ACTION_ADVANCEDINV,        _( "You can't move mass quantities while you're in your shell." ) },
        { ACTION_PICKUP,             _( "You can't pick anything up while you're in your shell." ) },
        { ACTION_PICKUP_ALL,         _( "You can't pick anything up while you're in your shell." ) },
        { ACTION_GRAB,               _( "You can't grab things while you're in your shell." ) },
        { ACTION_HAUL,               _( "You can't haul things while you're in your shell." ) },
        { ACTION_HAUL_TOGGLE,        _( "You can't haul things while you're in your shell." ) },
        { ACTION_BUTCHER,            _( "You can't butcher while you're in your shell." ) },
        { ACTION_PEEK,               _( "You can't peek around corners while you're in your shell." ) },
        { ACTION_DROP,               _( "You can't drop things while you're in your shell." ) },
        { ACTION_CRAFT,              _( "You can't craft while you're in your shell." ) },
        { ACTION_RECRAFT,            _( "You can't craft while you're in your shell." ) },
        { ACTION_LONGCRAFT,          _( "You can't craft while you're in your shell." ) },
        { ACTION_DISASSEMBLE,        _( "You can't disassemble while you're in your shell." ) },
        { ACTION_CONSTRUCT,          _( "You can't construct while you're in your shell." ) },
        { ACTION_CONTROL_VEHICLE,    _( "You can't operate a vehicle while you're in your shell." ) },
    };
}

static const std::set<action_id> actions_disabled_in_incorporeal {
    ACTION_OPEN,
    ACTION_CLOSE,
    ACTION_SMASH,
    ACTION_ADVANCEDINV,
    ACTION_PICKUP,
    ACTION_PICKUP_ALL,
    ACTION_GRAB,
    ACTION_HAUL,
    ACTION_HAUL_TOGGLE,
    ACTION_BUTCHER,
    ACTION_CRAFT,
    ACTION_RECRAFT,
    ACTION_LONGCRAFT,
    ACTION_DISASSEMBLE,
    ACTION_CONSTRUCT,
    ACTION_CONTROL_VEHICLE,
};

static std::map<action_id, std::string> get_actions_disabled_mounted()
{
    return std::map<action_id, std::string> {
        { ACTION_DISASSEMBLE,        _( "You can't disassemble items while you're riding." ) },
        { ACTION_CONSTRUCT,          _( "You can't construct while you're riding." ) },
        { ACTION_OPEN,               _( "You can't open things while you're riding." ) },
        { ACTION_ADVANCEDINV,        _( "You can't move mass quantities while you're riding." ) },
        { ACTION_PICKUP,             _( "You can't pick anything up while you're riding." ) },
        { ACTION_PICKUP_ALL,         _( "You can't pick anything up while you're riding." ) },
        { ACTION_GRAB,               _( "You can't grab things while you're riding." ) },
        { ACTION_HAUL,               _( "You can't haul things while you're riding." ) },
        { ACTION_HAUL_TOGGLE,        _( "You can't haul things while you're riding." ) },
        { ACTION_BUTCHER,            _( "You can't butcher while you're riding." ) },
        { ACTION_PEEK,               _( "You can't peek around corners while you're riding." ) },
        { ACTION_CRAFT,              _( "You can't craft while you're riding." ) },
        { ACTION_RECRAFT,            _( "You can't craft while you're riding." ) },
        { ACTION_LONGCRAFT,          _( "You can't craft while you're riding." ) },
    };
}

bool game::do_regular_action( action_id &act, avatar &player_character,
                              const std::optional<tripoint_bub_ms> &mouse_target, bool quick_pickup,
                              bool targeted_pickup, bool targeted_melee )
{
#if !defined(ENABLE_FP3D)
    ( void )quick_pickup;
    ( void )targeted_pickup;
    ( void )targeted_melee;
#endif
    map &here = get_map();

    item_location weapon = player_character.get_wielded_item();
    const bool in_shell = player_character.has_active_mutation( trait_SHELL2 )
                          || player_character.has_active_mutation( trait_SHELL3 );

    const std::map<action_id, std::string> actions_disabled_mounted = get_actions_disabled_mounted();
    const std::map<action_id, std::string> actions_disabled_in_shell = get_actions_disabled_in_shell();

    if( in_shell && actions_disabled_in_shell.count( act ) > 0 ) {
        add_msg( m_info, actions_disabled_in_shell.at( act ) );
        return true;
    }

    if( u.has_effect( effect_incorporeal ) && actions_disabled_in_incorporeal.count( act ) > 0 ) {
        add_msg( m_info, _( "You lack the substance to affect anything." ) );
        return true;
    }

    if( player_character.is_mounted() && actions_disabled_mounted.count( act ) > 0 ) {
        add_msg( m_info, actions_disabled_mounted.at( act ) );
        return true;
    }

#if defined(ENABLE_FP3D)
    // The active 3D camera selects the adjacent tile before native dispatch.
    // Releasing an already grabbed object needs no second selection.
    if( !mouse_target && fp3d_compositor::controls() == fp3d_input::mode::first_person_3d &&
        ( act == ACTION_GRAB || act == ACTION_OPEN || act == ACTION_CLOSE ||
          act == ACTION_SMASH || act == ACTION_DIR_DROP || act == ACTION_EXAMINE ||
          act == ACTION_EXAMINE_AND_PICKUP || act == ACTION_PICKUP || act == ACTION_CHAT ) &&
        !( act == ACTION_GRAB && player_character.get_grab_type() != object_type::NONE ) &&
        !( act == ACTION_SMASH && has_vehicle_control( player_character ) ) ) {
        return fp3d_interaction::begin_direction_selection( act );
    }
    if( targeted_melee && mouse_target ) {
        fp3d_interaction::melee( player_character, here, *mouse_target );
        return true;
    }
#endif
    switch( act ) {
        case ACTION_NULL: // dummy entry
        case NUM_ACTIONS: // dummy entry
        case ACTION_ACTIONMENU: // handled above
        case ACTION_MAIN_MENU:
        case ACTION_KEYBINDINGS:
            break;

        case ACTION_TIMEOUT:
            if( check_safe_mode_allowed( false ) ) {
                player_character.pause();
            }
            break;

        case ACTION_PAUSE:
            if( check_safe_mode_allowed() ) {
                player_character.pause();
            }
            break;

        case ACTION_CYCLE_MOVE:
            player_character.cycle_move_mode();
            break;

        case ACTION_CYCLE_MOVE_REVERSE:
            player_character.cycle_move_mode_reverse();
            break;

        case ACTION_RESET_MOVE:
            player_character.reset_move_mode();
            break;

        case ACTION_TOGGLE_RUN:
            player_character.toggle_run_mode();
            break;

        case ACTION_TOGGLE_CROUCH:
            player_character.toggle_crouch_mode();
            break;

        case ACTION_TOGGLE_PRONE:
            player_character.toggle_prone_mode();
            break;

        case ACTION_OPEN_MOVEMENT:
            open_movement_mode_menu();
            break;

        case ACTION_MOVE_FORTH:
        case ACTION_MOVE_FORTH_RIGHT:
        case ACTION_MOVE_RIGHT:
        case ACTION_MOVE_BACK_RIGHT:
        case ACTION_MOVE_BACK:
        case ACTION_MOVE_BACK_LEFT:
        case ACTION_MOVE_LEFT:
        case ACTION_MOVE_FORTH_LEFT:
            if( player_character.maybe_get_value( "remote_controlling" ) &&
                ( player_character.has_active_item( itype_radiocontrol ) ||
                  player_character.has_active_bionic( bio_remote ) ) ) {
                rcdrive( get_delta_from_movement_action( act, iso_rotate::yes ) );
            } else if( has_vehicle_control( player_character ) ) {
                // vehicle control uses x for steering and y for ac/deceleration,
                // so no rotation needed
                pldrive( get_delta_from_movement_action( act, iso_rotate::no ) );
            } else {
                point_rel_ms dest_delta = get_delta_from_movement_action( act, iso_rotate::yes );
                if( auto_travel_mode && !player_character.is_auto_moving() ) {
                    for( int i = 0; i < SEEX; i++ ) {
                        tripoint_bub_ms auto_travel_destination =
                            player_character.pos_bub() + dest_delta * ( SEEX - i );
                        destination_preview =
                            here.route( player_character, pathfinding_target::point( auto_travel_destination ) );
                        if( !destination_preview.empty() ) {
                            destination_preview.erase(
                                destination_preview.begin() + 1, destination_preview.end() );
                            player_character.set_destination( destination_preview );
                            break;
                        }
                    }
                    act = player_character.get_next_auto_move_direction();
                    const point_rel_ms dest_next = get_delta_from_movement_action( act, iso_rotate::yes );
                    if( dest_next == point_rel_ms::zero ) {
                        player_character.abort_automove();
                    }
                    dest_delta = dest_next;
                }
                if( !avatar_action::move( player_character, here, tripoint_rel_ms( dest_delta, 0 ) ) ) {
                    // auto-move should be canceled due to a failed move or obstacle
                    player_character.abort_automove();
                }

                if( get_option<bool>( "AUTO_FEATURES" ) && get_option<bool>( "AUTO_MOPPING" ) &&
                    weapon && weapon->has_flag( json_flag_MOP ) ) {
                    const bool is_blind = player_character.is_blind();
                    for( const tripoint_bub_ms &point : here.points_in_radius( player_character.pos_bub(), 1 ) ) {
                        bool did_mop = false;
                        if( is_blind ) {
                            // blind character have a 1/3 chance of actually mopping
                            if( one_in( 3 ) ) {
                                did_mop = here.mop_spills( point );
                            } else {
                                did_mop = here.terrain_moppable( point );
                            }
                        } else {
                            did_mop = here.mop_spills( point );
                        }
                        // iuse::mop costs 15 moves per use
                        if( did_mop ) {
                            player_character.mod_moves( -15 );
                        }
                    }
                }
            }
            break;
        case ACTION_MOVE_DOWN: {
            if( player_character.is_mounted() ) {
                auto *mon = player_character.mounted_creature.get();
                if( !mon->has_flag( mon_flag_RIDEABLE_MECH ) ) {
                    add_msg( m_info, _( "You can't go down stairs while you're riding." ) );
                    break;
                }
            }

            if( has_vehicle_control( player_character ) ) {
                const optional_vpart_position vp = here.veh_at( player_character.pos_bub() );
                if( vp && vp->vehicle().is_rotorcraft( here ) ) {
                    pldrive( tripoint_rel_ms::below );
                    break;
                }
            }

            if( !player_character.in_vehicle ) {
                // We're NOT standing on tiles with stairs, ropes, ladders etc
                if( !here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, player_character.pos_bub() ) ) {
                    std::vector<tripoint_bub_ms> pts;

                    // If levitating, just move straight down if possible.
                    if( player_character.has_flag( json_flag_LEVITATION ) &&
                        here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, player_character.pos_bub() ) ) {
                        pts.push_back( player_character.pos_bub() );
                    }

                    if( pts.empty() ) {
                        // Check tiles around player character for open air
                        for( const tripoint_bub_ms &p : here.points_in_radius( player_character.pos_bub(), 1 ) ) {
                            if( here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, p ) ) {
                                pts.push_back( p );
                            }
                        }
                    }

                    // If we found tiles with open air, prompt player with query on direction they want to climb
                    if( !pts.empty() ) {
                        const std::optional<tripoint_bub_ms> pnt = point_selection_menu( pts, false );
                        if( !pnt || ( get_creature_tracker().continuous_projection() &&
                                      realtime::modal_input_interrupted() ) ) {
                            break;
                        }

                        // If player selected direction, climb down there, and exit from the whole ACTION_MOVE_DOWN case
                        climb_down( *pnt );
                        break;
                    }
                }

                // If we're here, we might or might not be standing on tiles with stairs, ropes, ladders etc
                // In any case, attempt a descend
                vertical_move( -1, false );
            }
            break;
        }

        case ACTION_MOVE_UP:
            if( player_character.is_mounted() ) {
                auto *mon = player_character.mounted_creature.get();
                if( !mon->has_flag( mon_flag_RIDEABLE_MECH ) ) {
                    add_msg( m_info, _( "You can't go up stairs while you're riding." ) );
                    break;
                }
            }
            if( !player_character.in_vehicle ) {
                vertical_move( 1, false );
            } else if( has_vehicle_control( player_character ) ) {
                const optional_vpart_position vp = here.veh_at( player_character.pos_bub() );
                if( vp && vp->vehicle().is_rotorcraft( here ) ) {
                    pldrive( tripoint_rel_ms::above );
                }
            }
            break;

        case ACTION_OPEN:
            open( mouse_target );
            break;

        case ACTION_CLOSE:
            if( player_character.is_mounted() ) {
                auto *mon = player_character.mounted_creature.get();
                if( !mon->has_flag( mon_flag_RIDEABLE_MECH ) ) {
                    add_msg( m_info, _( "You can't close things while you're riding." ) );
                }
            } else if( mouse_target ) {
                doors::close_door( here, player_character, *mouse_target );
            } else {
                close();
            }
            break;

        case ACTION_SMASH:
            if( has_vehicle_control( player_character ) ) {
                handbrake( here );
            } else {
                smash( mouse_target );
            }
            break;

        case ACTION_EXAMINE:
        case ACTION_EXAMINE_AND_PICKUP:
#if defined(TILES) && defined(ENABLE_FP3D)
            if( mouse_target && fp3d_controller_menu_camera() &&
                !player_character.is_dead_state() && !player_character.is_mounted() &&
                mouse_target->z() == player_character.posz() &&
                square_dist( player_character.pos_bub( here ), *mouse_target ) <= 1 &&
                fp3d_controller_tile( here, *mouse_target ) ) {
                const auto vp = here.veh_at( *mouse_target );
                vehicle &car = vp->vehicle();
                const bool driving = car.player_in_control( here, player_character );
                std::function<void()> start_driving;
                if( !driving && player_character.in_vehicle &&
                    *mouse_target == player_character.pos_bub( here ) &&
                    vp.avail_part_with_feature( "CONTROLS" ) && !car.is_locked &&
                    !player_character.has_trait( trait_WAYFARER ) ) {
                    start_driving = [this]() { control_vehicle(); };
                }
                show_fp3d_vehicle_menu( car, here, *mouse_target, driving,
                                        act == ACTION_EXAMINE_AND_PICKUP, start_driving );
                break;
            }
#endif
            if( mouse_target ) {
                // Examine including item pickup if ACTION_EXAMINE_AND_PICKUP is used
                examine( *mouse_target, act == ACTION_EXAMINE_AND_PICKUP );
            } else {
                examine( act == ACTION_EXAMINE_AND_PICKUP );
            }
            break;

        case ACTION_ADVANCEDINV:
            create_advanced_inv();
            break;

        case ACTION_PICKUP:
        case ACTION_PICKUP_ALL:
#if defined(ENABLE_FP3D)
            if( quick_pickup && mouse_target ) {
                fp3d_interaction::quick_pickup( player_character, here, *mouse_target, targeted_pickup );
            } else if( act == ACTION_PICKUP && !mouse_target &&
                       fp3d_compositor::uses_hud() && fp3d_compositor::survival_menu_available() ) {
                if( const auto operation = fp3d_modern_ui::show( player_character, here, true );
                    operation && operation->kind != fp3d_inventory::operation_kind::completed ) {
                    fp3d_inventory::execute( *operation, player_character, here );
                }
            } else
#endif
            if( mouse_target ) {
                pickup( *mouse_target );
            } else {
                if( act == ACTION_PICKUP_ALL ) {
                    pickup_all();
                } else {
                    pickup();
                }
            }
            break;

        case ACTION_GRAB:
            grab( mouse_target );
            break;

        case ACTION_HAUL:
            haul();
            break;

        case ACTION_HAUL_TOGGLE:
            haul_toggle();
            break;

        case ACTION_BUTCHER:
            butcher( mouse_target );
            break;

        case ACTION_CHAT: {
#if defined(ENABLE_FP3D)
            const auto selected_npc = fp3d_inventory::take_talking_npc_id();
            if( mouse_target ) {
                if( npc *target = get_creature_tracker().creature_at<npc>( *mouse_target );
                    target && !target->is_dead_state() &&
                    ( !selected_npc || target->getID().get_value() == *selected_npc ) &&
                    realtime::can_speak_to_npc( player_character, *target, here ) ) {
                    player_character.talk_to( get_talker_for( *target ) );
                }
            } else
#endif
            chat();
            break;
        }

        case ACTION_PEEK:
#if defined(ENABLE_FP3D)
            if( mouse_target ) {
                if( square_dist( player_character.pos_bub( here ), *mouse_target ) <= 1 &&
                    fp3d_interaction::can_peek_window( player_character, here, *mouse_target ) ) {
                    peek( *mouse_target );
                }
                break;
            }
#endif
            peek();
            break;

        case ACTION_LIST_ITEMS:
            list_items_monsters();
            break;

        case ACTION_ZONES:
            zones_manager();
            break;

        case ACTION_LOOT:
            loot();
            break;

        case ACTION_INVENTORY:
            game_menus::inv::common();
            break;

        case ACTION_COMPARE:
            game_menus::inv::compare( std::nullopt );
            break;

        case ACTION_ORGANIZE:
            game_menus::inv::swap_letters();
            break;

        case ACTION_USE:
            // Shell-users are presumed to be able to mess with their inventories, etc
            // while in the shell.  Eating, gear-changing, and item use are OK.
            avatar_action::use_item( player_character );
            break;

        case ACTION_USE_WIELDED:
            player_character.use_wielded();
            break;

        case ACTION_WEAR:
            wear();
            break;

        case ACTION_TAKE_OFF:
            takeoff();
            break;

        case ACTION_EAT:
            if( !avatar_action::eat_here( player_character ) ) {
                avatar_action::eat_or_use( player_character, game_menus::inv::consume() );
            }
            break;

        case ACTION_OPEN_CONSUME:
            if( !avatar_action::eat_here( player_character ) ) {
                open_consume_item_menu();
            }
            break;

        case ACTION_READ:
            // Shell-users are presumed to have the book just at an opening and read it that way
            read();
            break;

        case ACTION_WIELD: {
            item_location loc = game_menus::inv::wield();
            if( loc ) {
                player_character.wield( loc );
            }
            break;
        }

        case ACTION_PICK_STYLE:
            player_character.martial_arts_data->pick_style( player_character );
            break;

        case ACTION_RELOAD_ITEM:
            reload_item();
            break;

        case ACTION_RELOAD_WEAPON:
            reload_weapon();
            break;

        case ACTION_RELOAD_WIELDED:
#if defined(ENABLE_FP3D)
            // Native selection prompts when several stacks match. Keep the
            // modern tap automatic, with native fallback for tools and nearby items.
            if( fp3d_compositor::controls() != fp3d_input::mode::original_2d &&
                !get_creature_tracker().continuous_projection() &&
                fp3d_reload_wheel::quick_reload( player_character, here, false ) ) {
                break;
            }
#endif
            reload_wielded();
            break;

        case ACTION_UNLOAD:
            avatar_action::unload( player_character );
            break;

        case ACTION_MEND:
            avatar_action::mend( player_character, item_location() );
            break;

        case ACTION_THROW: {
            item_location loc;
            avatar_action::plthrow( player_character, loc );
            break;
        }

        case ACTION_THROW_WIELDED: {
            avatar_action::plthrow_wielded( player_character );
            break;
        }

        case ACTION_FIRE:
#if defined(ENABLE_FP3D)
            if( ( fp3d_compositor::view_3d() || fp3d_compositor::modern_2d_world() ) &&
                modern_reach::throw_on_aim( player_character, player_character.get_wielded_item() ) ) {
                avatar_action::plthrow_wielded( player_character );
                break;
            }
            if( fp3d_compositor::controls() == fp3d_input::mode::first_person_3d &&
                !fp3d_compositor::overhead() ) {
                const item_location weapon = player_character.get_wielded_item();
                if( modern_reach::range( player_character, weapon ) ) {
                    fire();
                } else if( weapon && weapon->is_gun() && !weapon->is_gunmod() &&
                           weapon->gun_current_mode() && !weapon->gun_current_mode().melee() ) {
                    fire( fp3d_compositor::firing_target( weapon->gun_current_mode()->gun_range() ) );
                } else {
                    fp3d_interaction::fire( player_character, here );
                }
                break;
            }
            if( mouse_target && ( fp3d_compositor::controls() == fp3d_input::mode::modern_2d ||
                                  fp3d_compositor::overhead() ) ) {
                fire( here.get_abs( *mouse_target ) );
                break;
            }
#endif
            fire();
            break;

        case ACTION_CAST_SPELL:
            cast_spell();
            break;

        case ACTION_RECAST_SPELL:
            cast_spell( true );
            break;

        case ACTION_FIRE_BURST: {
            if( weapon ) {
                if( weapon->gun_set_mode( gun_mode_BURST ) || weapon->gun_set_mode( gun_mode_AUTO ) ) {
                    avatar_action::fire_wielded_weapon( player_character );
                }
            }
            break;
        }

        case ACTION_SELECT_FIRE_MODE:
            if( weapon && weapon->is_gun() && !weapon->is_gunmod() ) {
                if( weapon->gun_all_modes().size() > 1 ) {
                    weapon->gun_cycle_mode();
                } else {
                    add_msg( m_info, _( "Your %s has only one firing mode." ), weapon->tname() );
                }
            }
            break;

        case ACTION_SELECT_DEFAULT_AMMO:
            if( weapon && weapon->is_gun() && !weapon->is_gunmod() ) {
                if( weapon->has_flag( flag_RELOAD_ONE ) ||
                    weapon->has_flag( flag_RELOAD_AND_SHOOT ) ) {
                    item::reload_option opt = player_character.select_ammo( weapon, false );
                    if( !opt ) {
                        break;
                    } else if( player_character.ammo_location && opt.ammo == player_character.ammo_location ) {
                        player_character.add_msg_if_player( _( "Cleared ammo preferences for %s." ), weapon->tname() );
                        player_character.ammo_location = item_location();
                    } else if( player_character.has_item( *opt.ammo ) ) {
                        player_character.add_msg_if_player( _( "Selected %s as default ammo for %s." ), opt.ammo->tname(),
                                                            weapon->tname() );
                        player_character.ammo_location = opt.ammo;
                    } else {
                        player_character.add_msg_if_player(
                            _( "You need to keep that ammo on you to select it as default ammo." ) );
                    }
                }
            }
            break;

        case ACTION_INSERT_ITEM:
            insert_item();
            break;

        case ACTION_UNLOAD_CONTAINER:
            // You CAN drop things to your own tile while in the shell.
            unload_container();
            break;

        case ACTION_DROP:
            drop_in_direction( player_character.pos_bub() );
            break;
        case ACTION_DIR_DROP:
            if( const std::optional<tripoint_bub_ms> pnt = mouse_target ? mouse_target :
                choose_adjacent( _( "Drop where?" ) ) ) {
                if( *pnt != player_character.pos_bub() && in_shell ) {
                    add_msg( m_info, _( "You can't drop things to another tile while you're in your shell." ) );
                } else {
                    drop_in_direction( *pnt );
                }
            }
            break;
        case ACTION_BIONICS:
            player_character.power_bionics();
            break;
        case ACTION_MUTATIONS:
            player_character.power_mutations();
            break;

        case ACTION_SORT_ARMOR:
            player_character.worn.sort_armor( player_character );
            break;

        case ACTION_WAIT:
#if defined(ENABLE_FP3D)
            if( const auto request = fp3d_compositor::take_hud_command(); request ) {
                if( fp3d_compositor::has_time_controls() && !player_character.activity ) {
                    wait( player_character, request == fp3d_hud::command::wait_five ?
                          std::optional<time_duration>( 5_minutes ) : std::nullopt );
                }
                break;
            }
#endif
            wait( player_character );
            break;

        case ACTION_CRAFT:
#if defined(ENABLE_FP3D)
            player_character.craft( std::nullopt, fp3d_inventory::take_craft_recipe() );
#else
            player_character.craft();
#endif
            break;

        case ACTION_RECRAFT:
            player_character.recraft();
            break;

        case ACTION_LONGCRAFT:
            player_character.long_craft();
            break;

        case ACTION_DISASSEMBLE:
            if( player_character.controlling_vehicle ) {
                add_msg( m_info, _( "You can't disassemble items while driving." ) );
            } else {
                player_character.disassemble();
            }
            break;

        case ACTION_CONSTRUCT:
            if( player_character.in_vehicle ) {
                add_msg( m_info, _( "You can't construct while in a vehicle." ) );
            } else {
#if defined(ENABLE_FP3D)
                const auto group = fp3d_inventory::take_construction_group();
                if( !group.is_null() ) {
                    fp3d_construction::begin( group );
                } else
#endif
                construction_menu( false );
            }
            break;

        case ACTION_SLEEP:
#if defined(ENABLE_FP3D)
            if( fp3d_compositor::take_hud_command() == fp3d_hud::command::sleep &&
                ( !fp3d_compositor::has_time_controls() || player_character.activity ) ) {
                break;
            }
#endif
            sleep();
            break;

        case ACTION_CONTROL_VEHICLE:
#if defined(ENABLE_FP3D)
            if( fp3d_compositor::take_hud_command() == fp3d_hud::command::vehicle_control &&
                !fp3d_input::vehicle_controls_at( player_character, here ) ) {
                break;
            }
#endif
            if( player_character.is_mounted() ) {
                player_character.dismount();
            } else if( player_character.has_trait( trait_WAYFARER ) ) {
                add_msg( m_info, _( "You refuse to take control of this vehicle." ) );
            } else {
#if defined(TILES) && defined(ENABLE_FP3D)
                // E is dispatched as native CONTROL_VEHICLE while actually driving.
                if( fp3d_controller_menu_camera() && !remoteveh() &&
                    fp3d_input::vehicle_controls() &&
                    fp3d_controller_tile( here, player_character.pos_bub( here ) ) ) {
                    if( vehicle *car = fp3d_input::vehicle_controls_at( player_character, here ) ) {
                        show_fp3d_vehicle_menu( *car, here, player_character.pos_bub( here ), true );
                        break;
                    }
                }
#endif
                control_vehicle();
            }
            break;

        case ACTION_TOGGLE_AUTO_TRAVEL_MODE:
            auto_travel_mode = !auto_travel_mode;
            add_msg( m_info, auto_travel_mode ? _( "Auto travel mode ON!" ) : _( "Auto travel mode OFF!" ) );
            break;

        case ACTION_TOGGLE_SAFEMODE:
            if( safe_mode == SAFE_MODE_OFF ) {
                set_safe_mode( SAFE_MODE_ON );
                mostseen = 0;
                add_msg( m_info, _( "Safe mode ON!" ) );
            } else {
                turnssincelastmon = 0_turns;
                set_safe_mode( SAFE_MODE_OFF );
                add_msg( m_info, get_option<bool>( "AUTOSAFEMODE" )
                         ? _( "Safe mode OFF!  (Auto safe mode still enabled!)" ) : _( "Safe mode OFF!" ) );
            }
            if( player_character.has_effect( effect_laserlocked ) ) {
                player_character.remove_effect( effect_laserlocked );
                safe_mode_warning_logged = false;
            }
            break;

        case ACTION_TOGGLE_AUTOSAFE: {
            // Set Auto reactivate safe mode to x
            set_next_option( "AUTOSAFEMODE" );
            break;
        }

        case ACTION_IGNORE_ENEMY:
            if( safe_mode == SAFE_MODE_STOP ) {
                add_msg( m_info, _( "Ignoring enemy!" ) );
                for( auto &elem : player_character.get_mon_visible().new_seen_mon ) {
                    monster &critter = *elem;
                    critter.ignoring = rl_dist( player_character.pos_bub(), critter.pos_bub() );
                }
                set_safe_mode( SAFE_MODE_ON );
            } else if( player_character.has_effect( effect_laserlocked ) ) {
                if( player_character.has_trait( trait_PROF_CHURL ) ) {
                    add_msg( m_warning, _( "You make the sign of the cross." ) );
                } else {
                    add_msg( m_info, _( "Ignoring laser targeting!" ) );
                }
                player_character.remove_effect( effect_laserlocked );
                safe_mode_warning_logged = false;
            }
            break;

        case ACTION_WHITELIST_ENEMY:
            if( safe_mode == SAFE_MODE_STOP && !get_safemode().empty() ) {
                get_safemode().add_rule( get_safemode().lastmon_whitelist, Creature::Attitude::ANY, 0,
                                         rule_state::WHITELISTED );
                add_msg( m_info, _( "Creature whitelisted: %s" ), get_safemode().lastmon_whitelist );
                set_safe_mode( SAFE_MODE_ON );
                mostseen = 0;
            } else {
                get_safemode().show();
            }
            break;

        case ACTION_WORKOUT:
            player_character.assign_activity( workout_activity_actor( player_character.pos_bub() ) );
            break;

        case ACTION_SUICIDE:
            if( query_yn( _( "Abandon this character?" ) ) ) {
                if( query_yn( _( "This will kill your character.  Continue?" ) ) ) {
                    player_character.set_moves( 0 );
                    // The realtime death handler settles inventory exactly once, including
                    // an explicit abandonment. Classic games still place the corpse here.
                    if( !realtime_authority ) {
                        player_character.place_corpse( &here );
                    }
                    uquit = QUIT_SUICIDE;
                }
            }
            break;

        case ACTION_SAVE:
            if( query_yn( _( "Save and quit?" ) ) ) {
                if( save() ) {
                    player_character.set_moves( 0 );
                    uquit = QUIT_SAVED;
                }
            }
            break;

        case ACTION_QUICKSAVE:
            quicksave();
            return false;

        case ACTION_QUICKLOAD:
            quickload();
            return false;

        case ACTION_PL_INFO:
            player_character.disp_info( true );
            break;

        case ACTION_MAP:
            if( !here.is_outside( player_character.pos_bub() ) ) {
                uistate.overmap_visible_weather = false;
            }
            if( !get_timed_events().get( timed_event_type::OVERRIDE_PLACE ) ) {
                ui::omap::display();
            } else {
                add_msg( m_info, _( "You have no idea where you are." ) );
            }
            break;

        case ACTION_SKY:
            if( here.is_outside( player_character.pos_bub() ) ) {
                ui::omap::display_visible_weather();
            } else {
                add_msg( m_info, _( "You can't see the sky from here." ) );
            }
            break;

        case ACTION_MISSIONS:
            list_missions();
            break;

        case ACTION_DIARY:
            diary::show_diary_ui( u.get_avatar_diary() );
            break;

        case ACTION_FACTIONS:
            faction_manager_ptr->display();
            break;

        case ACTION_MORALE:
            player_character.disp_morale();
            break;

        case ACTION_MEDICAL:
            player_character.disp_medical();
            break;

        case ACTION_BODYSTATUS:
            display_bodygraph( get_player_character() );
            break;

        case ACTION_MESSAGES:
            Messages::display_messages();
            break;

        case ACTION_HELP:
            get_help().display_help();
            break;

        case ACTION_OPTIONS:
            get_options().show( true );
            break;

        case ACTION_AUTOPICKUP:
            get_auto_pickup().show();
            break;

        case ACTION_AUTONOTES:
            get_auto_notes_settings().show_gui();
            break;

        case ACTION_SAFEMODE:
            get_safemode().show();
            break;

        case ACTION_DISTRACTION_MANAGER:
            get_distraction_manager().show();
            break;

        case ACTION_COLOR:
            all_colors.show_gui();
            break;

        case ACTION_WORLD_MODS:
            world_generator->show_active_world_mods( world_generator->active_world->active_mod_order );
            break;

        case ACTION_DEBUG:
            if( MAP_SHARING::isCompetitive() && !MAP_SHARING::isDebugger() ) {
                break;    //don't do anything when sharing and not debugger
            }
#if defined(TILES) && defined(ENABLE_FP3D)
            debug_menu::debug( fp3d_compositor::requested() );
#else
            debug_menu::debug();
#endif
            break;

        case ACTION_TOGGLE_FULLSCREEN:
            toggle_fullscreen();
            break;

        case ACTION_TOGGLE_PIXEL_MINIMAP:
            toggle_pixel_minimap();
            break;

        case ACTION_TOGGLE_PANEL_ADM:
            panel_manager::get_manager().show_adm();
            break;

        case ACTION_RELOAD_TILESET:
            reload_tileset();
            break;

        case ACTION_TOGGLE_AUTO_FEATURES:
            // Set Auto Features to x
            set_next_option( "AUTO_FEATURES" );
            break;

        case ACTION_TOGGLE_AUTO_PULP_BUTCHER:
            // Set Auto pulp or butcher to x
            set_next_option( "AUTO_PULP_BUTCHER" );
            auto_features_warn();
            break;

        case ACTION_TOGGLE_AUTO_MINING:
            // Set Auto Mining to x
            set_next_option( "AUTO_MINING" );
            auto_features_warn();
            break;

        case ACTION_TOGGLE_THIEF_MODE:
            if( player_character.get_value( "THIEF_MODE" ).str() == "THIEF_ASK" ) {
                player_character.set_value( "THIEF_MODE", "THIEF_HONEST" );
                player_character.set_value( "THIEF_MODE_KEEP", "YES" );
                //~ Thief mode cycled between THIEF_ASK/THIEF_HONEST/THIEF_STEAL
                add_msg( _( "You will not pick up other peoples belongings." ) );
            } else if( player_character.get_value( "THIEF_MODE" ).str() == "THIEF_HONEST" ) {
                player_character.set_value( "THIEF_MODE", "THIEF_STEAL" );
                player_character.set_value( "THIEF_MODE_KEEP", "YES" );
                //~ Thief mode cycled between THIEF_ASK/THIEF_HONEST/THIEF_STEAL
                add_msg( _( "You will pick up also those things that belong to others!" ) );
            } else if( player_character.get_value( "THIEF_MODE" ).str() == "THIEF_STEAL" ) {
                player_character.set_value( "THIEF_MODE", "THIEF_ASK" );
                player_character.set_value( "THIEF_MODE_KEEP", "NO" );
                //~ Thief mode cycled between THIEF_ASK/THIEF_HONEST/THIEF_STEAL
                add_msg( _( "You will be reminded not to steal." ) );
            } else {
                // ERROR
                add_msg( _( "THIEF_MODE CONTAINED BAD VALUE [ %s ]!" ),
                         player_character.get_value( "THIEF_MODE" ).to_string() );
            }
            break;

        case ACTION_TOGGLE_AUTO_FORAGING:
            // Set Auto Foraging to x
            set_next_option( "AUTO_FORAGING" );
            auto_features_warn();
            break;

        case ACTION_TOGGLE_AUTO_PICKUP:
            // Set Auto pickup enabled to x
            set_next_option( "AUTO_PICKUP" );
            break;

        case ACTION_TOGGLE_HOUR_TIMER:
            toggle_debug_hour_timer();
            break;

        case ACTION_TOGGLE_DEBUG_MODE:
            if( MAP_SHARING::isCompetitive() && !MAP_SHARING::isDebugger() ) {
                break;    //don't do anything when sharing and not debugger
            }
            handle_debug_mode();
            break;

        case ACTION_TOGGLE_PREVENT_OCCLUSION:
            set_next_option( "PREVENT_OCCLUSION" );
            break;

        case ACTION_ZOOM_IN:
        case ACTION_ZOOM_OUT:
#if defined(ENABLE_FP3D)
            if( fp3d_compositor::modern_2d_input() ) {
                set_zoom( modern_2d_zoom_step( get_zoom(), act == ACTION_ZOOM_IN ) );
                break;
            }
#endif
            if( act == ACTION_ZOOM_IN ) {
                zoom_in();
            } else {
                zoom_out();
            }
            mark_main_ui_adaptor_resize();
            break;

        case ACTION_ITEMACTION:
#if defined(ENABLE_FP3D)
            if( fp3d_inventory::pending() ) {
                fp3d_inventory::execute_pending( player_character, here );
            } else
#endif
            item_action_menu();
            break;

        case ACTION_AUTOATTACK:
            avatar_action::autoattack( player_character, here );
            break;

        default:
            break;
    }

    return true;
}

bool game::handle_action()
{
#if defined(ENABLE_FP3D)
    fp3d_regression::turn_probe dispatch_probe( "dispatch_prepare" );
    fp3d_compositor::begin_action();
    fp3d_inventory::clear_pending();
    std::optional<fp3d_interaction::request> arrival;
#endif
    map &here = get_map();

    std::string action;
    input_context ctxt;
    action_id act = ACTION_NULL;
    user_turn current_turn;
    avatar &player_character = get_avatar();
#if defined(ENABLE_FP3D)
    dispatch_probe.stage( "dispatch_input" );
#endif
    // Check if we have an auto-move destination.
    const bool follows_destination = player_character.has_destination();
#if defined(ENABLE_FP3D)
    fp3d::walk_redraw::previous_action_followed_destination = follows_destination;
#endif
    if( follows_destination ) {
        act = player_character.get_next_auto_move_direction();
        if( act == ACTION_NULL ) {
            add_msg( m_info, _( "Auto-move canceled" ) );
            player_character.abort_automove();
            return false;
        }
        handle_key_blocking_activity();
    } else if( player_character.has_destination_activity() ) {
        // starts destination activity after the player successfully reached his destination
        player_character.start_destination_activity();
#if defined(ENABLE_FP3D)
        arrival = fp3d_interaction::take_2d_arrival();
        if( !arrival ) { return false; }
        action = action_ident( arrival->action );
#else
        return false;
#endif
    } else if( uistate.open_menu ) {
        // make a copy so that uistate.open_menu can be assigned a new function
        // during the execution of the copied old function
        std::optional<std::function<void()>> open_menu_tmp = std::nullopt;
        std::swap( uistate.open_menu, open_menu_tmp );
        open_menu_tmp.value()();
        return false;
    } else {
        // No auto-move, ask player for input
        ctxt = get_player_input( action );
#if defined(ENABLE_FP3D)
        fp3d_input::route_world_inventory( action );
#endif
    }

#if defined(ENABLE_FP3D)
    on_out_of_scope clear_hud_request( []() { fp3d_compositor::take_hud_command(); } );
    dispatch_probe.stage( "dispatch_resolve" );
#endif
#if defined(ENABLE_FP3D)
    if( ( action == "QUIT" || action == "FP3D_CANCEL_DIRECTION" ||
          action == action_ident( ACTION_MAIN_MENU ) ) &&
        fp3d_compositor::view_3d() && fp3d_interaction::direction_selection_pending() ) {
        fp3d_interaction::cancel_direction_selection();
        add_msg( m_info, "已取消目标选择。" );
        return false;
    }
#endif

    // Remove asynchronous animations if any action taken before the input timeout
    // Otherwise repeated input can cause animations to accumulate as the timeout is never reached
    g->void_async_anim_curses();
#if defined(TILES)
    tilecontext->void_async_anim();
#else
    // Curses does not redraw itself so do it here
    g->invalidate_main_ui_adaptor();
#endif

    bool veh_ctrl = has_vehicle_control( player_character );

    // If performing an action with right mouse button, co-ordinates
    // of location clicked.
    std::optional<tripoint_bub_ms> mouse_target;
    bool quick_pickup = false;
    bool targeted_pickup = false;
    bool targeted_melee = false;
#if defined(ENABLE_FP3D)
    if( arrival ) {
        mouse_target = arrival->position;
        quick_pickup = arrival->quick_pickup;
        targeted_pickup = arrival->targeted_pickup;
        targeted_melee = arrival->targeted_melee;
    }
    const bool select_overhead_direction = fp3d_compositor::overhead() &&
                                           fp3d_interaction::direction_selection_pending() &&
                                           ( action == "SELECT" || action == "FP3D_INTERACT" ||
                                             action == "FP3D_INTERACT_LONG" );
    if( fp3d_compositor::overhead() && fp3d_interaction::direction_selection_pending() &&
        !select_overhead_direction && action != "TIMEOUT" && action != "ANY_INPUT" ) {
        const bool cancel_only = action == "SEC_SELECT" ||
                                 fp3d_interaction::direction_selection_action() == look_up_action( action );
        fp3d_interaction::cancel_direction_selection();
        if( cancel_only ) {
            return false;
        }
    }
    if( fp3d_controller_menu_camera() && !fp3d_interaction::direction_selection_pending() &&
        !player_character.is_dead_state() && !player_character.is_mounted() &&
        ( action == "FP3D_INTERACT" || action == "FP3D_INTERACT_LONG" ) ) {
        const auto standing = player_character.pos_bub( here );
        const auto target = fp3d_compositor::interaction_target();
        std::optional<tripoint_bub_ms> controller;
        if( target && fp3d_interaction::valid( *target, player_character, here ) ) {
            const auto position = here.get_bub( target->position );
            if( target->type != fp3d_targeting::kind::creature &&
                fp3d_controller_tile( here, position ) ) {
                controller = position;
            }
        }
        if( !controller && ( veh_ctrl || !target ||
                             !fp3d_interaction::valid( *target, player_character, here ) ) &&
            fp3d_controller_tile( here, standing ) ) {
            controller = standing;
        }
        if( controller ) {
            const auto vp = here.veh_at( *controller );
            vehicle &car = vp->vehicle();
            const bool driving = car.player_in_control( here, player_character );
            const bool can_drive = *controller == standing && player_character.in_vehicle &&
                                   vp.avail_part_with_feature( "CONTROLS" ) &&
                                   !player_character.has_trait( trait_WAYFARER );
            std::function<void()> start_driving;
            if( !driving && can_drive && !car.is_locked ) {
                start_driving = [this]() { control_vehicle(); };
            }
            if( action == "FP3D_INTERACT_LONG" ) {
                show_fp3d_vehicle_menu( car, here, *controller, driving, false, start_driving );
                return true;
            }
            fp3d_vehicle_popup_choice choice;
            {
                local_vehicle_status_window popup( fp3d_hud::vehicle_status( player_character, here, car ),
                                                  can_drive || driving );
                choice = popup.run();
            }
            const auto live = here.veh_at( *controller );
            if( !live || &live->vehicle() != &car || !fp3d_controller_tile( here, *controller ) ||
                square_dist( player_character.pos_bub( here ), *controller ) > 1 ) {
                return false;
            }
            if( choice == fp3d_vehicle_popup_choice::stop_driving ) {
                return stop_from_vehicle_status( player_character, here, car, standing );
            }
            if( choice == fp3d_vehicle_popup_choice::control && can_drive && !driving ) {
                control_vehicle();
                return true;
            }
            if( choice == fp3d_vehicle_popup_choice::devices ) {
                show_fp3d_vehicle_menu( car, here, *controller, driving, false, start_driving );
                return true;
            }
            return false;
        }
    }
    if( action == "FP3D_VEHICLE_DEVICES" ) {
        const bool from_hud = fp3d_compositor::take_hud_command() == fp3d_hud::command::vehicle_devices;
        if( ( !veh_ctrl && !from_hud ) || player_character.is_dead_state() ||
            player_character.is_mounted() || player_character.has_trait( trait_WAYFARER ) ) {
            return false;
        }
        vehicle *car = fp3d_input::vehicle_controls_at( player_character, here );
        auto controls_pos = player_character.pos_bub( here );
        if( vehicle *remote = remoteveh(); veh_ctrl && remote ) {
            car = nullptr;
            for( const vpart_reference &part : remote->get_avail_parts( "REMOTE_CONTROLS" ) ) {
                controls_pos = part.pos_bub( here );
                car = remote;
                break;
            }
        }
        if( !car ) { return false; }
        show_fp3d_vehicle_menu( *car, here, controls_pos, veh_ctrl );
        return true;
    }
    if( action == "FP3D_RELOAD_LONG" && fp3d_compositor::controls() != fp3d_input::mode::original_2d ) {
        const auto options = fp3d_reload_wheel::collect( player_character, here );
        const auto selected = fp3d_reload_wheel::choose( options );
        return selected && options.start( player_character, here, *selected, false );
    }
    if( fp3d_compositor::modern_overhead_context() && !veh_ctrl &&
        !fp3d_interaction::direction_selection_pending() &&
        ( action == "FP3D_INTERACT" || action == "FP3D_INTERACT_LONG" ) ) {
        const auto target = fp3d_compositor::cursor_context_target();
        if( !target ) { return false; }
        const auto position = here.get_bub( target->position );
        const auto choices = fp3d_interaction::context_2d_entries( position, player_character,
                             here, &*target );
        if( choices.empty() ) { return false; }
        std::optional<fp3d_quick_menu::entry> choice;
        if( action == "FP3D_INTERACT_LONG" ) {
            point cursor;
            MousePositionPixels( &cursor.x, &cursor.y );
            choice = fp3d_quick_menu::show_dropdown( choices, cursor );
        } else if( const auto *primary = fp3d_interaction::default_context_entry( choices ) ) {
            choice = *primary;
        }
        if( !choice ) { return false; }
        player_character.clear_destination();
        destination_preview.clear();
        const auto intent = fp3d_interaction::resolve_2d_choice( *choice, position, player_character,
                            here, &*target );
        if( !intent ) { return false; }
        act = intent->action;
        mouse_target = intent->position;
        quick_pickup = intent->quick_pickup;
        targeted_pickup = intent->targeted_pickup;
        targeted_melee = intent->targeted_melee;
    } else if( select_overhead_direction || action.compare( 0, 5, "FP3D_" ) == 0 ) {
        if( !fp3d_compositor::turn_based() &&
            !( ( action == "FP3D_PANEL" || action == fp3d_input::inventory_panel ||
                 action == "FP3D_ACTIONS" ) &&
               fp3d_compositor::survival_menu_available() ) ) {
            return false;
        }
        const auto target = select_overhead_direction ? fp3d_compositor::cursor_context_target() :
                            fp3d_compositor::turn_based() ?
                            fp3d_compositor::interaction_target() : std::nullopt;
        const auto intent = select_overhead_direction ?
                            fp3d_interaction::confirm_direction_selection( target, player_character, here, true ) :
                            fp3d_interaction::resolve( action, target, player_character, here );
        if( !intent ) {
            return false;
        }
        action = action_ident( intent->action );
        mouse_target = intent->position;
        quick_pickup = intent->quick_pickup;
        targeted_pickup = intent->targeted_pickup;
        targeted_melee = intent->targeted_melee;
        player_character.clear_destination();
        destination_preview.clear();
    }
#endif

    if( uquit == QUIT_WATCH && action == "QUIT" ) {
        uquit = QUIT_DIED;
        return false;
    }

    if( act == ACTION_NULL ) {
        act = look_up_action( action );

        if( act == ACTION_KEYBINDINGS ) {
            // Native 2D already handles help inside its input context. The 3D
            // profile selector is dispatched below, after resolving the key.
#if defined(ENABLE_FP3D)
            if( !fp3d_compositor::requested() )
#endif
            { return false; }
        }

        if( act == ACTION_MAIN_MENU ) {
            if( uquit == QUIT_WATCH ) {
                return false;
            }
            // No auto-move actions have or can be set at this point.
            player_character.clear_destination();
            destination_preview.clear();
            act = handle_main_menu();
            if( act == ACTION_NULL ) {
                return false;
            }
        }

        if( act == ACTION_ACTIONMENU ) {
            if( uquit == QUIT_WATCH ) {
                return false;
            }
            // No auto-move actions have or can be set at this point.
            player_character.clear_destination();
            destination_preview.clear();
            act = handle_action_menu( here );
            if( act == ACTION_NULL ) {
                return false;
            }
#if defined(__ANDROID__)
            if( get_option<bool>( "ANDROID_ACTIONMENU_AUTOADD" ) && ctxt.get_category() == "DEFAULTMODE" ) {
                add_best_key_for_action_to_quick_shortcuts( act, ctxt.get_category(), false );
            }
#endif
        }

        if( act == ACTION_KEYBINDINGS ) {
            player_character.clear_destination();
            destination_preview.clear();
#if defined(ENABLE_FP3D)
            if( fp3d_compositor::requested() &&
                ( fp3d_compositor::controls() != fp3d_input::mode::original_2d ||
                  fp3d_input::is_mode_settings_key( ctxt.get_raw_input() ) ) ) {
                act = fp3d_input::display_bindings( ctxt );
            } else
#endif
            {
                act = ctxt.display_menu( true );
            }
            if( act == ACTION_NULL ) {
                return false;
            }
        }

        if( can_action_change_worldstate( act ) ) {
            user_action_counter += 1;
        }

        if( act == ACTION_CLICK_AND_DRAG ) {
            // Need to return false to avoid disrupting actions like character mouse movement that require two clicks
            return false;
        }

        if( act == ACTION_SELECT || act == ACTION_SEC_SELECT ) {
#if defined(ENABLE_FP3D)
            std::optional<fp3d_targeting::target> context_target;
#endif
            // Mouse button click
            if( veh_ctrl ) {
                // No mouse use in vehicle
                return false;
            }

            if( player_character.is_dead_state() ) {
                // do not allow mouse actions while dead
                return false;
            }

#if defined(ENABLE_FP3D)
            // The overhead camera has no native terrain window behind it: the
            // click target is the snapshot cell under the mouse, resolved with
            // the same camera the frame was drawn with.
            const auto quick_monster = act == ACTION_SELECT ?
                                       ( fp3d_compositor::overhead() ? fp3d_compositor::pointer_monster( true ) :
                                         tilecontext ? tilecontext->monster_at_pixel( ctxt.get_raw_input().mouse_pos ) : std::nullopt ) :
                                       std::nullopt;
            if( quick_monster && fp3d_interaction::can_quick_melee( player_character, here,
                    here.get_bub( *quick_monster ) ) ) {
                mouse_target = here.get_bub( *quick_monster );
                targeted_melee = true;
                player_character.clear_destination();
                destination_preview.clear();
            } else if( fp3d_compositor::overhead() ) {
                if( act == ACTION_SEC_SELECT ) {
                    context_target = fp3d_compositor::take_secondary_select_target();
                    if( !context_target ) {
                        context_target = fp3d_compositor::overhead_context_target();
                    }
                }
                const auto picked = act == ACTION_SEC_SELECT ?
                                    ( context_target ? std::optional<tripoint_abs_ms>( context_target->position ) :
                                      std::nullopt ) : fp3d_compositor::pointer_tile();
                if( !picked || !here.inbounds( here.get_bub( *picked ) ) ) {
                    DebugLog( D_INFO, D_MAIN ) << "fp3d: overhead_context v4 dropped dispatch target";
                    return false;
                }
                mouse_target = here.get_bub( *picked );
            } else
#endif
            {
                const std::optional<tripoint_bub_ms> mouse_pos = ctxt.get_coordinates( w_terrain,
                        ter_view_p.raw().xy(),
                        true );
                if( !mouse_pos ) {
                    return false;
                }
                if( !player_character.sees( here, *mouse_pos ) ) {
                    // Not clicked in visible terrain
                    return false;
                }
                mouse_target = mouse_pos;
            }

            if( act == ACTION_SELECT ) {
                // Note: The following has the potential side effect of
                // setting auto-move destination state in addition to setting
                // act.
#if defined(ENABLE_FP3D)
                if( targeted_melee ) {
                    act = ACTION_SMASH; // Explicit target dispatch, never a movement command.
                } else
#endif
                if( !try_get_left_click_action( act, *mouse_target ) ) {
                    return false;
                }
            } else if( act == ACTION_SEC_SELECT ) {
#if defined(ENABLE_FP3D)
                if( ( fp3d_compositor::modern_2d_world() || fp3d_compositor::overhead() ) &&
                    modern_reach::throw_on_aim( player_character, player_character.get_wielded_item() ) ) {
                    act = ACTION_THROW_WIELDED;
                    player_character.clear_destination();
                    destination_preview.clear();
                } else if( fp3d_compositor::controls() == fp3d_input::mode::modern_2d ||
                           fp3d_compositor::overhead() ) {
                    if( !context_target ) {
                        context_target = fp3d_interaction::tile_target( *mouse_target, player_character, here );
                    }
                    if( !context_target ) { return false; }
                    const auto choices = fp3d_interaction::context_2d_entries( *mouse_target, player_character,
                                         here, &*context_target );
                    if( choices.empty() ) { return false; }
                    const auto choice = fp3d_quick_menu::show_dropdown( choices, ctxt.get_raw_input().mouse_pos );
                    if( !choice ) { return false; }
                    player_character.clear_destination();
                    destination_preview.clear();
                    const auto intent = fp3d_interaction::resolve_2d_choice( *choice, *mouse_target,
                                        player_character, here, &*context_target );
                    if( !intent ) { return false; }
                    act = intent->action;
                    mouse_target = intent->position;
                    quick_pickup = intent->quick_pickup;
                    targeted_pickup = intent->targeted_pickup;
                    targeted_melee = intent->targeted_melee;
                } else
#endif
                if( !try_get_right_click_action( act, *mouse_target ) ) {
                    return false;
                }
            }
        } else if( act != ACTION_TIMEOUT ) {
            // act has not been set for an auto-move, so clearing possible
            // auto-move destinations. Since initializing an auto-move with
            // the mouse may span across multiple actions, we do not clear the
            // auto-move destination if the action is only a timeout, as this
            // would require the user to double click quicker than the
            // timeout delay.
            player_character.clear_destination();
            destination_preview.clear();
        }
    }

    if( act == ACTION_NULL ) {
        const input_event &&evt = ctxt.get_raw_input();
        if( !evt.sequence.empty() ) {
            const int ch = evt.get_first_input();
            if( !get_option<bool>( "NO_UNKNOWN_COMMAND_MSG" ) ) {
                std::string msg = string_format( _( "Unknown command: \"%s\" (%ld)" ), evt.long_description(), ch );
                if( const std::optional<std::string> hint =
                        press_x_if_bound( ACTION_KEYBINDINGS ) ) {
                    msg = string_format( "%s\n%s", msg,
                                         string_format( _( "%s at any time to see and edit keybindings relevant to "
                                                           "the current context." ),
                                                        *hint ) );
                }
                add_msg( m_info, msg );
            }
        }
        return false;
    }

    // This has no action unless we're in a special game mode.
    gamemode->pre_action( act );

    int before_action_moves = player_character.get_moves();
#if defined(ENABLE_FP3D)
    const tripoint_abs_ms fp3d_before = player_character.pos_abs();
    fp3d_regression::action_started();
#endif

    // These actions are allowed while deathcam is active. Registered in game::get_player_input
    if( uquit == QUIT_WATCH || !player_character.is_dead_state() ) {
        do_deathcam_action( act, player_character );
    }

#if defined(ENABLE_FP3D)
    dispatch_probe.stage( "dispatch_execute" );
#endif
    // actions allowed only while alive
    if( !player_character.is_dead_state() ) {
        if( !do_regular_action( act, player_character, mouse_target, quick_pickup, targeted_pickup,
                                targeted_melee ) ) {
            return false;
        }
    }
#if defined(ENABLE_FP3D)
    dispatch_probe.stage( "dispatch_finalize" );
#endif
    if( act != ACTION_TIMEOUT
#if defined(ENABLE_FP3D)
        && !fp3d_compositor::turn_based()
#endif
      ) {
        player_character.mod_moves( -current_turn.moves_elapsed() );
    }
    gamemode->post_action( act );
#if defined(ENABLE_FP3D)
    const point_rel_ms fp3d_step = player_character.in_vehicle || player_character.is_mounted() ?
                                 point_rel_ms::zero : get_delta_from_movement_action( act, iso_rotate::yes );
    fp3d_compositor::movement_finished( fp3d_before, player_character.pos_abs(),
                                       tripoint_rel_ms( fp3d_step, 0 ) );
#endif

    player_character.movecounter = ( !player_character.is_dead_state() ? ( before_action_moves -
                                     player_character.get_moves() ) : 0 );
    dbg( D_INFO ) << string_format( "%s: [%d] %d - %d = %d", action_ident( act ),
                                    to_turn<int>( calendar::turn ), before_action_moves, player_character.movecounter,
                                    player_character.get_moves() );
    return !player_character.is_dead_state();
}
