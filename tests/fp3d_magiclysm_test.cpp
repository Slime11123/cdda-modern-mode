#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <SDL3_image/SDL_image.h>
#include <cmath>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "event.h"
#include "event_bus.h"
#include "event_subscriber.h"
#include "explosion.h"
#include "fp3d_spell_fx.h"
#include "fp3d_spell_map.h"
#include "options.h"
#include "options_helpers.h"
#include "fp3d_spell_preview.h"
#include "imgui/imgui_impl_sdlrenderer3.h"
#include "fp3d_peer_view.h"
#include "fp3d_spell_mode.h"
#include "fp3d_inventory.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_reload_wheel.h"
#include "game.h"
#include "global_vars.h"
#include "item.h"
#include "inventory.h"
#include "json.h"
#include "json_loader.h"
#include "vehicle.h"
#include "scoped_crafter.h"
#include "item_location.h"
#include "itype.h"
#include "iuse.h"
#include "iuse_actor.h"
#include "magic.h"
#include "magic_spell_effect_helpers.h"
#include "magiclysm_test_spells.h"
#include "map.h"
#include "map_helpers.h"
#include "mapdata.h"
#include "monster.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "point.h"
#include "realtime_modal_input.h"
#include "realtime_player_simulation.h"
#include "realtime_regions.h"
#include "realtime_spell_cast.h"
#include "realtime_spell_choice.h"
#include "realtime_spell_picker.h"
#include "requirements.h"
#include "rng.h"
#include "scent_map.h"
#include "scoped_rng.h"
#include "timed_event.h"
#include "type_id.h"
#include "units.h"
#include "weather.h"

namespace
{
using namespace realtime;
using namespace std::chrono_literals;

// clear_avatar() does not reset outstanding damage over time. A spell may
// also queue an explosion or timed event that would hit the next fixture.
struct isolated_spell_world {
    avatar saved = std::exchange( get_avatar(), avatar() );
    timed_event_manager events = std::exchange( get_timed_events(), timed_event_manager() );
    std::vector<explosion_handler::queued_explosion> explosions =
        std::exchange( explosion_handler::_explosions, {} );

    isolated_spell_world() {
        get_avatar().setID( saved.getID(), false );
    }
    ~isolated_spell_world() {
        explosion_handler::_explosions = std::move( explosions );
        get_timed_events() = std::move( events );
        get_avatar() = std::move( saved );
    }
};

struct spell_outcome : event_subscriber {
    using event_subscriber::notify;
    std::vector<std::pair<character_id, spell_id>> success;
    void notify( const cata::event &e ) override {
        if( e.type() == event_type::spellcasting_finish && e.get<bool>( "success" ) ) {
            success.emplace_back( e.get<character_id>( "character" ), e.get<spell_id>( "spell" ) );
        }
    }
};

void prepare_mage( avatar &guest, const tripoint_bub_ms &origin )
{
    guest.set_body();
    guest.normalize();
    if( &guest != &get_avatar() ) {
        guest.setID( character_id( 82996 ) );
    }
    guest.setpos( get_map(), origin );
    guest.recalc_sight_limits();
    guest.set_int_bonus( 45 );
    guest.magic->set_mana( 30000 );
    guest.set_max_power_level( 2000_kJ );
    guest.set_power_level( 2000_kJ );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
}

void provide_requirements( avatar &mage, const spell &known )
{
    if( known.energy_source() == magic_energy_type::hp ) {
        mage.i_add( item( itype_id( "knife_hunting" ) ) );
    }
    if( !known.has_components() ) {
        return;
    }
    const auto add = [&]( const auto &groups ) {
        for( const auto &choices : groups ) {
            REQUIRE_FALSE( choices.empty() );
            const auto &first = choices.front().type.str() == "mana_potion_lesser" ||
                                choices.front().type.str() == "copper" ? choices.back() : choices.front();
            const int count = std::max( 1, std::abs( first.count ) );
            item sample( first.type, calendar::turn );
            if( sample.count_by_charges() ) {
                sample.charges = count;
            }
            if( sample.made_of( phase_id::LIQUID ) ) {
                const bool bulky = known.id().str().find( "mana_upgrade_" ) == 0;
                item bottle( itype_id( bulky ? "jug_plastic" : "bottle_twoliter" ) );
                REQUIRE( bottle.put_in( sample, pocket_type::CONTAINER ).success() );
                if( bulky ) {
                    get_map().add_item_or_charges( mage.pos_bub(), bottle );
                } else {
                    mage.i_add( bottle );
                }
            } else {
                for( int i = 0; i < ( sample.count_by_charges() ? 1 : count ); ++i ) {
                    mage.i_add( sample );
                }
            }
        }
    };
    add( known.components().get_components() );
    add( known.components().get_tools() );
}

} // namespace

TEST_CASE( "magiclysm_scroll_crosses_guest_map_windows", "[.][mp_magiclysm][magic_travel]" )
{
    const isolated_spell_world world;
    clear_map();
    clear_avatar();
    set_time_to_day();
    restore_on_out_of_scope restore_vars( get_globals().get_global_values() );
    map &here = get_map();
    avatar &host = get_avatar();
    const tripoint_bub_ms origin( 64, 65, 0 );
    host.setpos( here, origin + point::north );
    const auto host_pos = host.pos_abs();
    const auto home_map = here.get_abs_sub();
    avatar guest;
    prepare_mage( guest, origin );
    const auto start = guest.pos_abs();
    const auto destination = start + point( 180, 0 );
    REQUIRE_FALSE( here.inbounds( destination ) );
    const auto lease = region_for( here, destination );
    REQUIRE( lease );
    const auto far_tile = lease->get_bub( destination );
    lease->ter_set( far_tile, ter_str_id( "t_floor" ) );
    lease->furn_set( far_tile, furn_str_id( "f_null" ) );
    REQUIRE( lease->passable( far_tile ) );
    get_globals().set_global_value( "loc_forge_of_wonders", destination );
    const player_id local{ 1 }, remote{ 2 };
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), local, 30 );
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    const auto entity = sim.player_input( remote )->entity;
    const auto cast = [&]( item_location scroll, const tripoint_abs_ms &goal ) {
        REQUIRE( scroll );
        {
            const swap_map context( sim.guest_map( remote ) );
            REQUIRE( peer_magic_item( guest, scroll ) );
            const auto *method = scroll->type->get_use( "cast_spell" );
            REQUIRE( method );
            REQUIRE( method->get_actor_ptr()->use( &guest, *scroll, guest.pos_bub() ) );
            REQUIRE( valid_peer_cast( guest, guest.activity ) );
            guest.activity.moves_left = 1;
        }
        sim.step( 50ms, {} );
        REQUIRE_FALSE( guest.activity );
        REQUIRE( guest.pos_abs() == goal );
        REQUIRE( sim.guest_map( remote ).inbounds( goal ) );
        sim.step( 50ms, {} );
        const auto snapshot = sim.snapshot( remote, {} );
        REQUIRE( snapshot.entities.count( entity ) );
        const auto pos = snapshot.entities.at( entity ).position;
        CHECK( std::floor( pos.x ) == goal.x() );
        CHECK( std::floor( pos.y ) == goal.y() );
        CHECK( host.pos_abs() == host_pos );
        CHECK( here.get_abs_sub() == home_map );
        CHECK( &get_map() == &here );
    };
    cast( guest.i_add( item( itype_id( "forge_warp_scroll" ) ) ), destination );
    item_location back;
    for( const auto &loc : guest.all_items_loc() ) {
        if( loc->typeId().str() == "forge_return_warp_scroll" ) {
            back = loc;
            break;
        }
    }
    cast( back, start );
    CHECK( &sim.guest_map( remote ) == &here );
    CHECK_FALSE( guest.has_amount( itype_id( "forge_return_warp_scroll" ), 1 ) );
}

static void check_spell_pixels( fp3d_spell_mode::preview preview, int role, bool vortex,
                                const tripoint_abs_ms &origin, const tripoint_abs_ms &side )
{
    using namespace fp3d_realtime_range;
    const SDL_Rect view{ 0, 0, 480, 320 };
    SDL_Surface *surface = SDL_CreateSurface( view.w, view.h, SDL_PIXELFORMAT_RGBA32 );
    REQUIRE( surface );
    const on_out_of_scope free_surface( [&] { SDL_DestroySurface( surface ); } );
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer( surface );
    REQUIRE( renderer );
    const on_out_of_scope free_renderer( [&] { SDL_DestroyRenderer( renderer ); } );
    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext( context );
    const on_out_of_scope restore_context( [&] {
        ImGui::DestroyContext( context );
        ImGui::SetCurrentContext( previous );
    } );
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = { 480.f, 320.f };
    REQUIRE( ImGui_ImplSDLRenderer3_Init( renderer ) );
    const on_out_of_scope shutdown( [] { ImGui_ImplSDLRenderer3_Shutdown(); } );
    const float yaw = role == 2 ? 90.f : 0.f;
    const fp3d_camera::pose cameras[] = {
        fp3d_camera::orbit_pose( { 0, 60, 12 }, 0, 0 ),
        { yaw, 18.f, {} },
        fp3d_camera::third_person_pose( {}, yaw, 25.f, 4.f )
    };
    const auto flat = [&]( const tripoint_abs_ms &p, float sx, float sy ) {
        return SDL_FPoint{ 240.f + ( p.x() - origin.x() + sx ) * 18.f,
                           160.f + ( p.y() - origin.y() + sy ) * 18.f };
    };
    const auto sample = [&]( SDL_FPoint p ) {
        SDL_Color c{};
        REQUIRE( SDL_ReadSurfacePixel( surface, static_cast<int>( p.x ), static_cast<int>( p.y ),
                                       &c.r, &c.g, &c.b, &c.a ) );
        return c;
    };
    // Keep the color probe clear of the nine-pixel target reticle.
    const auto probe = vortex ? preview.target + ( role == 2 ? point( 0, 2 ) : point( 2, 0 ) ) :
                       preview.target;
    for( int mode = 0; mode <= 3; ++mode ) {
        CAPTURE( mode );
        SDL_FPoint xy = flat( probe, 0, 0 );
        if( mode ) {
            const auto projected = fp3d_camera::project( cameras[mode - 1], 1.5f,
                                   probe.x() - origin.x(), .06f, probe.y() - origin.y() );
            REQUIRE( projected );
            xy = { ( 1 + ( *projected )[0] ) * 240, ( 1 - ( *projected )[1] ) * 160 };
        }
        // Draw one visible missile and then toggle only the cosmetic layer.
        // The ordinary range probes below still run with effects disabled.
        const override_option hide_fx( "FP3D_SPELL_EFFECTS", "false" );
        for( const bool playback : { true, false } ) {
            const override_option opt( "FP3D_SPELL_EFFECTS", playback ? "true" : "false" );
            namespace fx = fp3d_spell_fx;
            fx::queue events{ { origin, preview.target, fx::element::arcane, fx::form::bolt,
                                0, 0, fx::clock::now() - 300ms } };
            const auto visible = []( const auto & ) { return true; };
            SDL_SetRenderDrawColor( renderer, 20, 20, 20, 255 );
            SDL_RenderClear( renderer );
            if( mode ) {
                fx::draw_world( events, renderer, view, origin, cameras[mode - 1], 1.5f, visible );
            } else {
                if( role == 2 ) {
                    ImGui_ImplSDLRenderer3_NewFrame();
                    ImGui::NewFrame();
                }
                fx::draw( events, renderer, role == 2 ? ImGui::GetBackgroundDrawList() : nullptr,
                          view, origin.z(), [&]( const tripoint_abs_ms &p, float ) {
                    return flat( p, 0, 0 );
                }, visible, 18.f );
                if( role == 2 ) {
                    ImGui::Render();
                    ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer );
                }
            }
            SDL_RenderPresent( renderer );
            CHECK( events.empty() == !playback );
            SDL_FPoint hit = flat( preview.target, 0, 0 );
            if( mode ) {
                const auto pos = fp3d_camera::project( cameras[mode - 1], 1.5f,
                                 preview.target.x() - origin.x(), .85f, preview.target.y() - origin.y() );
                REQUIRE( pos );
                hit = { ( 1 + ( *pos )[0] ) * 240, ( 1 - ( *pos )[1] ) * 160 };
            }
            const auto pixel = sample( hit );
            CHECK( ( pixel.b > 20 ) == playback );
            if( const char *dir = std::getenv( "CDDA_MAGIC_PIXEL_DIR" ); dir && playback && !vortex ) {
                const auto path = std::string( dir ) + "/spell-fx-" +
                                  std::to_string( role ) + "-" + std::to_string( mode ) + ".png";
                REQUIRE( IMG_SavePNG( surface, path.c_str() ) );
            }
        }
        for( int state = 0; state < 3; ++state ) {
            CAPTURE( state );
            preview.valid = state == 0;
            const auto *active = state == 2 ? nullptr : &preview;
            SDL_SetRenderDrawColor( renderer, 20, 20, 20, 255 );
            SDL_RenderClear( renderer );
            if( mode ) {
                draw_spell_3d( renderer, view, origin, cameras[mode - 1], 1.5f, active );
            } else if( role != 2 ) {
                draw_spell( renderer, view, origin.z(), active,
                [&]( const tripoint_abs_ms &p, float x, float y ) -> std::optional<SDL_FPoint> {
                    return flat( p, x, y );
                } );
            } else {
                ImGui_ImplSDLRenderer3_NewFrame();
                ImGui::NewFrame();
                if( active ) {
                    draw_spell_map( *ImGui::GetBackgroundDrawList(), *active, 18.f,
                    [&]( double x, double y ) {
                        return ImVec2( 240 + ( x - origin.x() - .5 ) * 18, 160 + ( y - origin.y() - .5 ) * 18 );
                    } );
                }
                ImGui::Render();
                ImGui_ImplSDLRenderer3_RenderDrawData( ImGui::GetDrawData(), renderer );
            }
            SDL_RenderPresent( renderer );
            if( const char *dir = std::getenv( "CDDA_MAGIC_PIXEL_DIR" ); dir && state == 0 ) {
                const auto path = std::string( dir ) + ( vortex ? "/vortex-" : "/storm-" ) +
                                  std::to_string( role ) + "-" + std::to_string( mode ) + ".png";
                REQUIRE( IMG_SavePNG( surface, path.c_str() ) );
            }
            const SDL_Color c = sample( xy );
            CAPTURE( xy.x, xy.y, int( c.r ), int( c.g ), int( c.b ) );
            if( state == 2 ) {
                CHECK( c.r == 20 );
                CHECK( c.g == 20 );
                CHECK( c.b == 20 );
            } else if( state == 1 ) {
                CHECK( c.r > c.g * 2 );
            } else if( vortex ) {
                CHECK( c.r > c.g );
                CHECK( c.g > c.b );
                if( !mode ) {
                    CHECK( sample( flat( preview.target, 0, 0 ) ).r == 20 );
                }
            } else {
                CHECK( c.b > c.g );
                CHECK( c.g > c.r );
                if( !mode ) {
                    const auto amber = sample( flat( side, 0, 0 ) );
                    CHECK( amber.r > amber.g );
                    CHECK( amber.g > amber.b );
                }
            }
        }
    }
}

TEST_CASE( "magiclysm_private_spell_range_pixels", "[.][mp_magiclysm][magic_pixels]" )
{
    const int role = GENERATE( 0, 1, 2 );
    CAPTURE( role );
    const isolated_spell_world world;
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    auto &primary = get_avatar();
    avatar visitor;
    const tripoint_bub_ms origin( 64, 65, 0 );
    const auto ally = origin + point( 24, 0 );
    prepare_mage( visitor, role == 2 ? origin : ally );
    primary.setpos( here, role == 2 ? ally : origin );
    auto &caster = role == 2 ? visitor : primary;
    native_player_simulation sim( *g, here, primary, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    if( role ) {
        REQUIRE( sim.attach_guest( remote, visitor, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( role ) {
            sim.detach_guest( remote );
        }
    } );
    const bool vortex = GENERATE( false, true );
    const std::string name = vortex ? "voidmage_horizon_vortex" : "storm_shipwrecker";
    CAPTURE( name );
    const spell_id id( name );
    caster.magic->learn_spell( id, caster, true );
    auto &sp = caster.magic->get_spell( id );
    sp.set_level( caster, 25 );
    sim.step( 50ms, {} );
    const auto center = caster.pos_abs() + ( role == 2 ? point( 5, 0 ) : point( 0, -5 ) );
    const auto side = caster.pos_abs() + ( role == 2 ? point( -3, 0 ) : point( 0, 3 ) );
    const auto rng = rng_get_engine();
    const auto aim = fp3d_spell_mode::footprint( caster, sp, center );
    REQUIRE( aim.valid );
    CHECK( aim.variable == vortex );
    CHECK( bool( rng == rng_get_engine() ) );
    const auto contains = []( const auto &layer, const auto &p ) {
        return std::find( layer.begin(), layer.end(), p ) != layer.end();
    };
    CHECK( contains( aim.area, center ) == !vortex );
    CHECK( contains( aim.wave, side ) == !vortex );
    restore_on_out_of_scope local( fp3d_spell_mode::overlay );
    if( role != 2 ) {
        fp3d_spell_mode::overlay = aim;
        check_spell_pixels( *fp3d_spell_mode::overlay, role, vortex, caster.pos_abs(), side );
        return;
    }
    using namespace fp3d_multiplayer;
    restore_on_out_of_scope selection( fp3d_spell_mode::selected );
    fp3d_spell_mode::selected.emplace();
    fp3d_spell_mode::selected->id = name;
    const auto host_target = primary.pos_abs() + point( 0, -5 );
    fp3d_spell_mode::overlay = fp3d_spell_mode::footprint( primary, sp, host_target );
    peer_map authority;
    authority.version = 1;
    authority.aimed_spells[name] = sp.range( caster );
    authority.cells[{ center.x(), center.y() }] = { "t_grass", "", "" };
    for( const auto *layer : { &aim.area, &aim.wave } ) {
        for( const auto &p : *layer ) {
            authority.cells[{ p.x(), p.y() }] = { "t_grass", "", "" };
        }
    }
    const auto hidden = side + point::west;
    const auto memory = side + point( -2, 0 );
    if( !vortex ) {
        REQUIRE( contains( aim.wave, hidden ) );
        REQUIRE( contains( aim.wave, memory ) );
        authority.cells.erase( { hidden.x(), hidden.y() } );
        authority.cells.at( { memory.x(), memory.y() } ).remembered = true;
    }
    peer_view screen;
    screen.players.emplace_back();
    auto &owner = screen.players.front();
    owner.id = caster.realtime_entity_id();
    owner.x = caster.pos_abs().x() + .5;
    owner.y = caster.pos_abs().y() + .5;
    owner.z = caster.posz();
    screen.terrain = authority;
    screen.preview_visible = true;
    const auto request = screen.preview_request( name, center );
    REQUIRE_FALSE( request.empty() );
    const auto response = authority.spell_preview( caster, request );
    REQUIRE_FALSE( response.empty() );
    CHECK( ( response.find( "\"wave\"" ) != std::string::npos ) == !vortex );
    screen.receive_inventory( response );
    const auto *shown = screen.visible_spell_overlay();
    REQUIRE( shown );
    REQUIRE( shown->target == center );
    CHECK( shown->valid );
    CHECK( shown->variable == vortex );
    CHECK( shown->area.size() == aim.area.size() );
    CHECK( shown->wave.size() == aim.wave.size() - ( vortex ? 0 : 2 ) );
    CHECK_FALSE( contains( shown->wave, hidden ) );
    CHECK_FALSE( contains( shown->wave, memory ) );
    CHECK( fp3d_spell_mode::overlay->target == host_target );
    check_spell_pixels( *shown, role, vortex, caster.pos_abs(), side );
    fp3d_spell_mode::selected->wand = "different_source";
    CHECK_FALSE( screen.visible_spell_overlay() );
    fp3d_spell_mode::selected->wand.clear();
    owner.y += 1;
    CHECK_FALSE( screen.visible_spell_overlay() );
    owner.y -= 1;
    screen.preview_visible = false;
    CHECK_FALSE( screen.visible_spell_overlay() );
}

TEST_CASE( "magiclysm_secondary_flame_footprint_follows_living_targets", "[.][mp_magiclysm][magic_flames]" )
{
    const int role = GENERATE( 0, 1, 2 );
    CAPTURE( role );
    const isolated_spell_world world;
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    auto &primary = get_avatar();
    avatar visitor;
    const tripoint_bub_ms origin( 64, 65, 0 );
    const auto ally = origin + point( 24, 0 );
    prepare_mage( visitor, role == 2 ? origin : ally );
    primary.setpos( here, role == 2 ? ally : origin );
    auto &caster = role == 2 ? visitor : primary;
    auto &other = role == 2 ? primary : visitor;
    native_player_simulation sim( *g, here, primary, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    if( role ) {
        REQUIRE( sim.attach_guest( remote, visitor, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( role ) {
            sim.detach_guest( remote );
        }
    } );
    const spell_id flames( "kelvinist_set_everyone_on_fire" );
    caster.magic->learn_spell( flames, caster, true );
    auto &sp = caster.magic->get_spell( flames );
    sp.set_level( caster, 25 );
    const auto center = origin + point( 6, 0 );
    const auto near_edge = origin + point( 17, 0 );
    const auto expected = here.get_abs( ally );
    const auto reaches = [&]( const fp3d_spell_mode::preview &view ) {
        return std::find( view.area.begin(), view.area.end(), expected ) != view.area.end();
    };
    sim.step( 50ms, {} );
    const auto before = fp3d_spell_mode::footprint( caster, sp, here.get_abs( center ) );
    REQUIRE( before.valid );
    CHECK_FALSE( reaches( before ) );
    auto &victim = spawn_test_monster( "mon_zombie", near_edge );
    victim.realtime_next_decision = sim.time().action_time + 30s;
    sim.step( 50ms, {} );
    const auto rng = rng_get_engine();
    const auto extended = fp3d_spell_mode::footprint( caster, sp, here.get_abs( center ) );
    REQUIRE( reaches( extended ) );
    CHECK( extended.valid == ( role == 0 ) );
    CHECK( bool( rng == rng_get_engine() ) );
    CHECK_FALSE( victim.maybe_get_value( "kelvinist_explosion_level" ) );
    CHECK_FALSE( other.has_effect( efftype_id( "onfire" ) ) );
    // Make the caster a secondary victim at close range. The native
    // fire effect must never be attached to a null Character body part.
    victim.setpos( here, origin + point( 3, 0 ) );
    const auto local = fp3d_spell_mode::footprint( caster, sp, here.get_abs( center ) );
    CHECK_FALSE( reaches( local ) );
    REQUIRE( local.valid );
    sp.cast_all_effects( caster, center );
    CHECK( caster.has_effect( efftype_id( "onfire" ), bodypart_id( "torso" ) ) );
    CHECK_FALSE( other.has_effect( efftype_id( "onfire" ) ) );
}

TEST_CASE( "spell_shortcuts_reopen_for_the_same_character_only", "[.][modern_magic]" )
{
    using namespace fp3d_spell_mode;
    load_shortcuts( "test/solo" );
    selection key;
    key.id = "dimension_door";
    key.locked_monster = 19;
    key.layer = 1;
    shortcuts[4] = key;
    REQUIRE( save_shortcuts() );
    load_shortcuts( "test/guest" );
    CHECK_FALSE( shortcuts[4] );
    load_shortcuts( "test/solo" );
    REQUIRE( shortcuts[4] );
    CHECK( shortcuts[4]->id == key.id );
    CHECK( shortcuts[4]->locked_monster == 0 );
    CHECK( shortcuts[4]->layer == 0 );
    shortcuts[4].reset();
    REQUIRE( save_shortcuts() );
    load_shortcuts( "test/solo" );
    CHECK_FALSE( shortcuts[4] );
    load_shortcuts( "" );
}

TEST_CASE( "modern_magic_movement_deck_and_crystal_loading", "[.][modern_magic]" )
{
    const int role = GENERATE( 0, 1, 2 );
    const int scenario = GENERATE( 0, 1, 2, 3, 4 );
    CAPTURE( role, scenario );
    const isolated_spell_world world;
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &here = get_map();
    auto &primary = get_avatar();
    avatar visitor;
    auto &caster = role == 2 ? visitor : primary;
    auto &other = role == 2 ? primary : visitor;
    const tripoint_bub_ms origin( 64, 65, 0 );
    if( role != 2 ) {
        visitor.set_body();
        visitor.normalize();
        visitor.setID( character_id( 82996 ) );
    }
    other.setpos( here, origin + point( -12, 0 ) );
    prepare_mage( caster, origin );
    native_player_simulation sim( *g, here, primary, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( role ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, visitor, 0 ) );
    }
    const on_out_of_scope leave( [&] {
        if( role ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    const scoped_crafter crafter( caster );
    player_command cmd;
    const auto tick = [&] {
        ++cmd.sequence;
        sim.step( 50ms, { { player_id{ role == 2 ? 2u : 1u }, cmd } } );
    };
    if( scenario < 2 ) {
        using namespace fp3d_inventory;
        item mana( itype_id( "crystallized_mana" ) );
        mana.charges = 10;
        auto ammo = caster.i_add( mana );
        auto crystal = caster.i_add( item( itype_id( "small_mana_crystal" ) ) );
        caster.set_wielded_item( item( itype_id( "wand_magic_missile_minor" ) ) );
        auto wand = caster.get_wielded_item();
        // A live admission server assigns identities when publishing inventory.
        ammo->realtime_item_id = 85001;
        crystal->realtime_item_id = 85002;
        wand->realtime_item_id = 85003;
        const auto reload = [&]( const item_location &from, const item_location &to ) {
            const auto targets = realtime_reload_targets( from, caster, here );
            REQUIRE( std::find( targets.begin(), targets.end(), to ) != targets.end() );
            operation action;
            action.kind = operation_kind::use;
            action.use_method = reload_from_inventory;
            action.items.emplace_back( from, 1 );
            action.destination = to;
            if( role == 2 ) {
                fp3d_multiplayer::inventory_session server;
                if( scenario == 1 && to == wand ) {
                    server.handle( caster, here, "reload" );
                } else {
                    fp3d_multiplayer::inventory_snapshot client;
                    REQUIRE( client.read( server.handle( caster, here, "open" ) ) );
                    const auto index = [&]( const item_location &where ) {
                        const auto it = std::find_if( client.details.begin(), client.details.end(),
                        [&]( const auto &row ) { return row.id == where->realtime_item_id; } );
                        REQUIRE( it != client.details.end() );
                        return static_cast<int>( it - client.details.begin() );
                    };
                    const int src = index( from );
                    const int dest = index( to );
                    CAPTURE( src, dest, from->typeId().str(), to->typeId().str() );
                    const auto &offer = client.details[src].reload_targets;
                    REQUIRE( std::find( offer.begin(), offer.end(), dest ) != offer.end() );
                    client.request( src, "load_into", dest );
                    server.next_request = {};
                    server.handle( caster, here, client.pending );
                }
                REQUIRE( caster.activity.id() == activity_id( "ACT_RELOAD" ) );
            } else if( scenario == 1 && to == wand ) {
                REQUIRE( fp3d_reload_wheel::quick_reload( caster, here, true ) );
            } else {
                REQUIRE( start_realtime_inventory_reload( action, caster, here ) );
            }
            for( int i = 0; i < 150 && caster.activity; ++i ) {
                tick();
            }
            REQUIRE_FALSE( caster.activity );
        };
        reload( ammo, crystal );
        REQUIRE( crystal->ammo_remaining() == 10 );
        reload( crystal, wand );
        REQUIRE( wand->magazine_current() );
        CHECK( wand->ammo_remaining() == 10 );
        return;
    }
    const bool summon = scenario == 4;
    const spell_id id( summon ? "summon_bear" : "dimension_door" );
    caster.magic->learn_spell( id, caster, true );
    auto &known = caster.magic->get_spell( id );
    known.set_level( caster, known.get_max_level( caster ) );
    caster.set_skill_level( known.skill(), 20 );
    const auto target = origin + tripoint_rel_ms( summon ? 4 : 7, 0, summon ? 0 : 1 );
    for( const auto &pt : here.points_in_radius( target, 6, 0 ) ) {
        here.ter_set( pt, ter_id( "t_floor" ) );
    }
    here.ter_set( origin + point::east, ter_id( "t_wall" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    REQUIRE( free_ground_target( known ) );
    CHECK_FALSE( pointer_spell_target( caster, known, origin + point( 25, 0 ) ) );
    REQUIRE( pointer_spell_target( caster, known, target ) );
    const auto start = [&] {
        if( role == 2 ) {
            fp3d_multiplayer::peer_map controls;
            controls.version = 1;
            controls.aimed_spells[id.str()] = known.range( caster );
            const auto pos = here.get_abs( target );
            REQUIRE( controls.interact( visitor,
                                        R"({"sequence":1,"version":1,"ground_spell":")" + id.str() +
                                        R"(","ground_z":)" + std::to_string( pos.z() ) + R"(,"token":0,"x":)" +
                                        std::to_string( pos.x() ) + R"(,"y":)" + std::to_string( pos.y() ) + "}" ) );
        } else {
            REQUIRE( fp3d_spell_mode::begin_pointer_spell( caster, id.str(), target ) );
        }
        REQUIRE( caster.activity );
    };
    if( scenario == 2 ) {
        auto *car = here.add_vehicle( vproto_id( "bicycle" ), origin, 90_degrees, 0, 0, false );
        REQUIRE( car );
        const on_out_of_scope cleanup( [&] {
            if( caster.in_vehicle ) {
                here.unboard_passenger( caster, caster.pos_bub( here ) );
            }
            here.destroy_vehicle( car );
        } );
        here.board_vehicle( origin, &caster );
        REQUIRE( caster.in_vehicle );
        start();
        REQUIRE( valid_spell_cast( caster, caster.activity ) );
        caster.activity.moves_left = 0;
        finish_spell_cast( caster );
        CHECK_FALSE( caster.in_vehicle );
        CHECK( caster.posz() == 1 );
    } else if( summon ) {
        start();
        caster.activity.moves_left = 0;
        finish_spell_cast( caster );
        CHECK( get_creature_tracker().creature_at<monster>( target ) );
    } else {
        start();
        caster.activity.moves_left = caster.activity.moves_total = 5000;
        cmd.movement.y = 1;
        for( int i = 0; i < 10; ++i ) {
            tick();
        }
        REQUIRE( caster.activity );
        CHECK( caster.activity.moves_left < 5000 );
        CHECK( caster.pos_bub( here ) != origin );
        caster.activity.moves_left = 0;
        finish_spell_cast( caster );
        CHECK( caster.posz() == 1 );
    }
}

TEST_CASE( "magiclysm_learned_spell_resolves_for_its_owner", "[.][mp_magiclysm][magic_cast_matrix]" )
{
    // Run one isolated world fixture per learned spell. The observer below
    // checks a successful cast, not merely that a route exists in the menu.
    const std::string role = GENERATE( "guest", "solo", "host" );
    const bool remote_cast = role == "guest";
    const bool connected = role != "solo";
    const auto &names = magiclysm_learnable_spells();
    REQUIRE( names.size() == 370 );
    for( const std::string &name : names ) {
        const spell_id id( name );
        const auto &effect = id->effect_name;
        const bool picker = name == "animist_slow_food_rotting_spell" ||
                            name == "earthshaper_repair_metal_stone" || name == "kelvinist_heat_food" ||
                            name == "magus_diamond_imbuement" || name == "technomancer_create_ups_connection" ||
                            name == "druid_disinfectant" || name == "druid_summon_brambles" ||
                            name == "eshaper_spawn_tools" || effect == "translocate" ||
                            spell( id ).energy_source() == magic_energy_type::hp;
        DYNAMIC_SECTION( role << "/" << name ) {
            const isolated_spell_world world;
            clear_map();
            clear_avatar();
            set_time_to_day();
            restore_on_out_of_scope restore_vars( get_globals().get_global_values() );
            const scoped_rng_restore restore_rng;
            rng_get_engine().seed( 34816 );
            auto &here = get_map();
            auto &primary = get_avatar();
            avatar visitor;
            auto &caster = remote_cast ? visitor : primary;
            auto &other = remote_cast ? primary : visitor;
            const tripoint_bub_ms origin( 64, 65, 0 );
            if( !remote_cast ) {
                visitor.set_body();
                visitor.normalize();
                visitor.setID( character_id( 82996 ) );
            }
            other.setpos( here, origin + point( -58, 0 ) );
            const auto other_pos = other.pos_abs();
            prepare_mage( caster, origin );
            native_player_simulation sim( *g, here, primary, get_creature_tracker(), get_weather(),
                                          get_timed_events(), get_scent(), player_id{ 1 }, 30 );
            const player_id remote{ 2 };
            if( connected ) {
                REQUIRE( sim.attach_guest( remote, visitor, 0 ) );
            }
            const on_out_of_scope leave( [&] {
                if( connected ) {
                    sim.detach_guest( remote );
                }
            } );
            const scoped_crafter crafter( caster );
            caster.magic->learn_spell( id, caster, true );
            auto &known = caster.magic->get_spell( id );
            known.set_level( caster, name == "recover_pain" ? 1 : known.get_max_level( caster ) );
            caster.set_skill_level( known.skill(), 20 );
            CAPTURE( name );
            if( name == "technomancer_far_sight" || name == "technomancer_far_sight_plus" ) {
                caster.i_add( item( itype_id( "chisel" ) ) );
                caster.i_add( item( itype_id( "copper_circlet" ) ) );
            }
            if( name == "magus_word_of_recall" ) {
                caster.set_value( "magus_teleport_mark", here.get_abs( origin + point( 3, 0 ) ) );
            }
            if( name == "earthshaper_repair_metal_stone" || name == "magus_diamond_imbuement" ) {
                item blade( itype_id( "longsword" ) );
                if( name == "earthshaper_repair_metal_stone" ) {
                    blade.set_damage( 1000 );
                }
                caster.set_wielded_item( blade );
            }
            if( name == "technomancer_create_ups_connection" ) {
                item light( itype_id( "flashlight" ) );
                REQUIRE( light.put_in( item( itype_id( "medium_battery_cell" ) ),
                                       pocket_type::MAGAZINE_WELL ).success() );
                caster.i_add( light );
            }
            if( name == "kelvinist_heat_food" || name == "animist_slow_food_rotting_spell" ) {
                caster.i_add( item( itype_id( "apple" ) ) );
            }
            if( name == "druid_disinfectant" ) {
                const bodypart_id arm( "arm_l" );
                caster.set_part_hp_cur( arm, caster.get_part_hp_max( arm ) - 10 );
                caster.add_effect( efftype_id( "bite" ), 1_hours, arm );
            }
            if( name == "translocate_self" ) {
                const auto gate = origin + point( 3, 0 );
                here.furn_set( gate, furn_str_id( "f_magiclysm_translocator_gate" ) );
                std::ostringstream data;
                JsonOut out( data );
                out.start_object();
                out.member( "known_teleporters" );
                out.start_array();
                out.start_object();
                out.member( "name", "test" );
                out.member( "position", project_to<coords::omt>( here.get_abs( gate ) ) );
                out.end_object();
                out.end_array();
                out.end_object();
                caster.translocators.deserialize( json_loader::from_string( data.str() ).get_object() );
            }
            const auto adjacent = origin + point::east;
            if( script_aim( name ) ) {
                here.ter_set( origin, ter_str_id( "t_dirt" ) );
                here.ter_set( adjacent, ter_str_id( name == "druid_wood_living_tree_spell" ?
                                                   "t_tree" : "t_dirt" ) );
                if( name == "goblin_tame_warg_spell" ) {
                    auto &wolf = spawn_test_monster( "mon_wolf", adjacent );
                    wolf.realtime_next_decision = sim.time().action_time + 30s;
                }
            }
            if( name.find( "mana_upgrade_" ) == 0 ) {
                caster.i_add( item( itype_id( "silver_infuser" ) ) );
                caster.i_add( item( itype_id( "silver_circlet" ) ) );
            }
            if( name.find( "animist_summon_decaying_boneclub" ) == 0 ) {
                caster.set_wielded_item( item( itype_id( "laevateinn" ) ) );
            }
            provide_requirements( caster, known );
            const bool random = peer_random_spell( known );
            const bool self = peer_personal_spell( known ) || peer_centered_spell( caster, known );
            const auto range = known.range( caster );
            const auto tile = effect == "recharge_vehicle" ? adjacent :
                              origin + point( std::min( 6, std::max( 1, range ) ), 0 );
            if( effect == "recharge_vehicle" ) {
                auto *car = here.add_vehicle( vproto_id( "car" ), origin + point( 4, 0 ), 0_degrees, 0, 0, false );
                REQUIRE( car );
                car->realtime_entity_id = 4567;
            }
            std::optional<tripoint_bub_ms> target;
            if( !self || random ) {
                if( known.is_valid_target( spell_target::hostile ) || known.is_valid_target( spell_target::ally ) ) {
                    const std::string victim = name == "technomancer_robot_shutdown" ||
                                               name == "robot_disabler_explosion" ? "mon_secubot" :
                                               name == "druid_beguile_savage_beast" ? "mon_wolf" :
                                               name == "spirit_walk" ? "mon_wisp" :
                                               name == "holographic_transposition" ? "mon_mirror_image" : "mon_zombie";
                    auto &mon = spawn_test_monster( victim, tile );
                    if( !known.is_valid_target( spell_target::hostile ) ) {
                        mon.friendly = -1;
                    }
                    mon.realtime_next_decision = sim.time().action_time + 30s;
                }
                if( !random ) {
                    target = tile;
                }
            } else if( !known.is_valid_target( spell_target::none ) &&
                       !( peer_centered_spell( caster, known ) && range <= 0 ) ) {
                target = origin;
            }
            sim.step( 50ms, {} );
            // The payment assertions require a legal balance. A synthetic
            // overfull mana pool gets clamped on its first debit.
            caster.magic->set_mana( picker ? caster.magic->max_mana( caster ) : 30000 );
            caster.set_stamina( caster.get_stamina_max() );
            CAPTURE( range, self, random, caster.get_stamina(), known.energy_cost( caster ),
                     caster.is_armed(), caster.has_quality( quality_id( "CUT" ) ) );
            REQUIRE( known.can_cast( caster ) );
            REQUIRE( known.spell_fail( caster ) == 0.0f );
            const bool centered = ( !peer_personal_spell( known ) && peer_centered_spell( caster, known ) ) ||
                                  ( peer_self_spell( known ) && peer_aimed_spell( known ) && range > 0 );
            if( ( target && *target != origin ) || centered || random || script_aim( name ) ) {
                const auto center = here.get_abs( script_aim( name ) ? adjacent : target.value_or( origin ) );
                const auto before_preview = rng_get_engine();
                const auto aim = fp3d_spell_mode::footprint( caster, known, center );
                REQUIRE( aim.valid );
                CHECK( bool( before_preview == rng_get_engine() ) );
                if( random ) {
                    CHECK( aim.variable );
                    REQUIRE_FALSE( aim.area.empty() );
                    CHECK( std::find( aim.area.begin(), aim.area.end(), center ) == aim.area.end() );
                    CHECK_FALSE( fp3d_spell_mode::footprint( caster, known, here.get_abs( adjacent ) ).valid );
                    if( effect == "summon" ) {
                        CHECK( std::any_of( aim.area.begin(), aim.area.end(), [&]( const tripoint_abs_ms &p ) {
                            return rl_dist( center, p ) > range;
                        } ) );
                    }
                }
                if( std::getenv( "CDDA_MAGIC_PIXEL_DIR" ) ) {
                    std::cout << "spell-preview " << role << " " << name << " " << aim.area.size()
                              << " " << aim.wave.size() << " " << aim.variable << std::endl;
                }
                if( name == "gamma_burst" || name == "magus_push_nearby_enemies_back" ||
                    name == "technomancer_knifeshot_superior" || name == "necrotic_gaze" ) {
                    // Even an empty tile in this beam or blast should be legible.
                    CHECK( aim.area.size() > 1 );
                }
                if( name == "cause_rot" ) {
                    REQUIRE( aim.area.size() > 4096 );
                }
                if( remote_cast ) {
                    using namespace fp3d_multiplayer;
                    restore_on_out_of_scope selection( fp3d_spell_mode::selected );
                    fp3d_spell_mode::selected.reset();
                    peer_map authority;
                    authority.version = 1;
                    if( centered || random || script_aim( name ) ) {
                        authority.self_spells = { name };
                    } else {
                        authority.aimed_spells[name] = range;
                    }
                    authority.cells[{ center.x(), center.y() }] = { "t_grass", "", "" };
                    std::set<tripoint_abs_ms> expected( aim.area.begin(), aim.area.end() );
                    for( const auto &p : expected ) {
                        authority.cells[{ p.x(), p.y() }] = { "t_grass", "", "" };
                    }
                    for( const auto &p : aim.wave ) {
                        authority.cells[{ p.x(), p.y() }] = { "t_grass", "", "" };
                    }
                    if( name == "cause_rot" ) {
                        const auto hidden = center + point( 2, 0 );
                        const auto memory = center + point( -2, 0 );
                        REQUIRE( expected.erase( hidden ) );
                        REQUIRE( expected.erase( memory ) );
                        authority.cells.erase( { hidden.x(), hidden.y() } );
                        authority.cells.at( { memory.x(), memory.y() } ).remembered = true;
                    }
                    peer_view screen;
                    screen.players.emplace_back();
                    screen.players.front().id = caster.realtime_entity_id();
                    screen.players.front().x = caster.pos_abs().x() + .5;
                    screen.players.front().y = caster.pos_abs().y() + .5;
                    screen.players.front().z = caster.posz();
                    screen.terrain = authority;
                    screen.preview_visible = true;
                    const auto request = screen.preview_request( name, center );
                    REQUIRE_FALSE( request.empty() );
                    const auto response = authority.spell_preview( caster, request );
                    REQUIRE_FALSE( response.empty() );
                    if( name == "cause_rot" ) {
                        REQUIRE( response.find( "\"runs\"" ) != std::string::npos );
                        CHECK( response.size() < aim.area.size() );
                    }
                    screen.receive_inventory( response );
                    const auto *shown = screen.visible_spell_overlay();
                    REQUIRE( shown );
                    CHECK( shown->valid );
                    CHECK( shown->variable == aim.variable );
                    CHECK( shown->target == center );
                    CHECK( shown->area.size() == expected.size() );
                    CHECK( shown->wave.size() == aim.wave.size() );
                    const std::set<tripoint_abs_ms> wave( shown->wave.begin(), shown->wave.end() );
                    CHECK( std::all_of( aim.wave.begin(), aim.wave.end(), [&]( const tripoint_abs_ms &p ) {
                        return wave.count( p );
                    } ) );
                    const std::set<tripoint_abs_ms> received( shown->area.begin(), shown->area.end() );
                    CHECK( received.size() == expected.size() );
                    CHECK( std::equal( expected.begin(), expected.end(), received.begin(), received.end() ) );
                }
            }
            const override_option show_effects( "FP3D_SPELL_EFFECTS", "true" );
            fp3d_spell_fx::reset();
            const on_out_of_scope clear_visuals( [] { fp3d_spell_fx::reset(); } );
            spell_outcome recorded;
            get_event_bus().subscribe( &recorded );
            std::uint64_t serial = 677;
            const auto start_cast = [&] {
                REQUIRE( caster.cast_spell( known, false, target ) );
                if( script_aim( name ) ) {
                    REQUIRE( valid_script_tile( caster, known, here.get_abs( adjacent ) ) );
                    caster.activity.coord_set.insert( here.get_abs( adjacent ) );
                }
                if( remote_cast ) {
                    REQUIRE( valid_peer_cast( caster, caster.activity ) );
                } else {
                    if( target && *target != origin && caster.activity.str_values.size() == 2 ) {
                        const auto *victim = get_creature_tracker().creature_at( *target );
                        caster.activity.str_values[1] = "pointer:" +
                                                        std::to_string( victim ? victim->realtime_entity_id() : 0 );
                    }
                    REQUIRE( valid_spell_cast( caster, caster.activity ) );
                }
                caster.activity.realtime_work_id = ++serial;
                caster.activity.moves_left = 0;
            };
            const int other_mana = other.magic->available_mana();
            const auto begin_at = caster.pos_abs();
            const int mana = caster.magic->available_mana();
            const int cost = known.energy_cost( caster );
            const bool blood = known.energy_source() == magic_energy_type::hp;
            const bool uses_mana = known.energy_source() == magic_energy_type::mana;
            std::optional<bodypart_id> part;
            int before_hp = 0;
            int before_max_hp = 0;
            item_location subject;
            bool extra_herb = false;
            const auto first_choice = [&]( const spell_group &group ) {
                REQUIRE_FALSE( group.options.empty() );
                const auto &row = group.options.front();
                if( group.kind == "hp" ) {
                    part = bodypart_str_id( row.id ).id();
                    before_hp = caster.get_part_hp_cur( *part );
                    before_max_hp = caster.get_part_hp_max( *part );
                    CHECK( row.count == cost );
                } else if( group.kind == "food" || group.kind == "subject" ) {
                    REQUIRE( row.sources.size() == 1 );
                    subject = row.sources.front();
                    if( group.kind == "food" ) {
                        CHECK( group.options.size() == ( extra_herb ? 2 : 1 ) );
                        REQUIRE( subject );
                        if( !extra_herb ) {
                            CHECK( subject->typeId() == itype_id( "apple" ) );
                        }
                    }
                }
            };
            enum class response { cancel, stale, confirm };
            const auto invalidate_choice = [&] {
                if( name == "translocate_self" ) {
                    here.furn_set( origin + point( 3, 0 ), furn_str_id( "f_null" ) );
                } else {
                    REQUIRE( subject );
                    subject.remove_item();
                    caster.i_add( item( itype_id( "apple" ) ) );
                }
            };
            const auto resolve = [&]( response action ) {
                const bool cancel = action == response::cancel;
                fp3d_multiplayer::peer_map room;
                if( remote_cast ) {
                    std::ostringstream data;
                    JsonOut out( data );
                    out.start_object();
                    room.publish_payment( caster, out );
                    out.end_object();
                }
                if( const auto offer = room.payment ) {
                    REQUIRE_FALSE( offer->groups.empty() );
                    fp3d_multiplayer::peer_view::selection_list list;
                    list.assignment = offer->assignment;
                    list.steps.resize( offer->groups.size() );
                    for( const auto &group : offer->groups ) {
                        first_choice( group );
                    }
                    if( !cancel ) {
                        list.answers.assign( offer->groups.size(), 1 );
                        if( offer->groups.back().kind == "food" ) {
                            auto &bits = list.steps.back().checked;
                            bits.assign( offer->groups.back().options.size(), '1' );
                        }
                    }
                    REQUIRE_FALSE( answer_spell_payment( other, *offer, list.answers ) );
                    if( action == response::stale ) {
                        invalidate_choice();
                    }
                    const auto request = list.reply( 1, 0 );
                    const bool accepted = room.interact( caster, request, nullptr, nullptr, &sim );
                    REQUIRE( accepted == ( action != response::stale ) );
                    if( action == response::stale ) {
                        CHECK( room.payment_warning == spell_refusal::changed );
                    }
                    CHECK_FALSE( room.interact( caster, request, nullptr, nullptr, &sim ) );
                    CHECK_FALSE( room.payment );
                } else if( !remote_cast && ( picker || known.has_components() ) ) {
                    modal_input_state menu;
                    menu.idle = [] {
                        FAIL( "Unexpected interactive prompt" );
                        return false;
                    };
                    auto previous = exchange_modal_input( std::move( menu ) );
                    const on_out_of_scope restore_menu( [&] {
                        exchange_modal_input( std::move( previous ) );
                    } );
                    int prompts = 0;
                    finish_local_spell_cast( caster, [&]( Character &owner, const spell_group &group,
                    const std::string &title ) {
                        ++prompts;
                        CHECK( &owner == &caster );
                        CHECK( title == known.name() );
                        first_choice( group );
                        if( action == response::stale ) {
                            invalidate_choice();
                        }
                        CHECK_FALSE( spell_cast_ready( caster.activity ) );
                        if( extra_herb ) {
                            return std::vector<int>{ 1, 2 };
                        }
                        return cancel ? std::vector<int>{} : std::vector<int>{ 1 };
                    } );
                    CHECK( prompts == ( picker ? 1 : 0 ) );
                } else {
                    REQUIRE_FALSE( picker );
                    finish_spell_cast( caster );
                }
            };
            if( picker ) {
                start_cast();
                resolve( response::cancel );
                REQUIRE( recorded.success.empty() );
                CHECK( fp3d_spell_fx::local.empty() );
                REQUIRE_FALSE( caster.activity );
                REQUIRE( caster.magic->available_mana() == mana );
                REQUIRE( caster.pos_abs() == begin_at );
                REQUIRE( other.magic->available_mana() == other_mana );
                if( part ) {
                    CHECK( caster.get_part_hp_cur( *part ) == before_hp );
                }
                REQUIRE( known.can_cast( caster ) );
            }
            if( name == "kelvinist_heat_food" || name == "animist_slow_food_rotting_spell" ||
                name == "translocate_self" ) {
                start_cast();
                resolve( response::stale );
                REQUIRE( recorded.success.empty() );
                CHECK( fp3d_spell_fx::local.empty() );
                REQUIRE_FALSE( caster.activity );
                REQUIRE( caster.magic->available_mana() == mana );
                REQUIRE( caster.pos_abs() == begin_at );
                if( name == "translocate_self" ) {
                    here.furn_set( origin + point( 3, 0 ), furn_str_id( "f_magiclysm_translocator_gate" ) );
                }
            }
            if( name == "animist_slow_food_rotting_spell" ) {
                caster.i_add( item( itype_id( "wild_herbs" ), calendar::turn, 1 ) );
                extra_herb = true;
            }
            start_cast();
            CHECK( fp3d_spell_fx::local.empty() );
            resolve( response::confirm );
            const auto visuals = remote_cast ?
                                 fp3d_multiplayer::creature_frame::capture( visitor, 10 ).spell_effects.size() :
                                 fp3d_spell_fx::local.size();
            CHECK( visuals <= 1 );
            if( remote_cast && caster.posz() != begin_at.z() ) {
                // Stone Slumber has already moved its owner underground.
                // A new floor's baseline must not replay the surface cast.
                CHECK( visuals == 0 );
            } else if( !random ) {
                CHECK( visuals == 1 );
            }
            if( extra_herb ) {
                int protected_count = 0;
                for( const auto &food : caster.all_items_loc() ) {
                    if( food && ( food->typeId() == itype_id( "wild_herbs" ) ||
                                  food->typeId() == itype_id( "apple" ) ) ) {
                        ++protected_count;
                        CHECK( food->has_flag( flag_id( "IRRADIATED" ) ) );
                    }
                }
                CHECK( protected_count == 2 );
            }
            if( picker ) {
                CHECK( other.magic->available_mana() == other_mana );
                if( blood ) {
                    REQUIRE( part );
                    // Demonic possession changes body size after paying.
                    // Character::calc_all_parts_hp scales current HP upward.
                    const float ratio = static_cast<float>( caster.get_part_hp_max( *part ) ) / before_max_hp;
                    CAPTURE( before_hp, before_max_hp, ratio, cost );
                    CHECK( caster.get_part_hp_cur( *part ) ==
                           static_cast<int>( std::ceil( ( before_hp - cost ) * ratio ) ) );
                } else if( uses_mana ) {
                    CHECK( caster.magic->available_mana() == mana - cost );
                }
                if( name == "translocate_self" ) {
                    CHECK( caster.pos_abs() == begin_at + point( 3, 0 ) );
                } else if( name == "druid_disinfectant" ) {
                    CHECK( caster.has_effect( efftype_id( "disinfected" ), bodypart_id( "arm_l" ) ) );
                    CHECK_FALSE( other.has_effect( efftype_id( "disinfected" ) ) );
                } else if( name == "druid_summon_brambles" ) {
                    CHECK( here.furn( adjacent ) == furn_str_id( "f_druid_brambles" ).id() );
                } else if( name == "eshaper_spawn_tools" ) {
                    CHECK( caster.has_amount( itype_id( "eshaper_hammer" ), 1 ) );
                    CHECK_FALSE( other.has_amount( itype_id( "eshaper_hammer" ), 1 ) );
                } else if( name == "earthshaper_repair_metal_stone" ) {
                    REQUIRE( subject );
                    CHECK( subject->damage() < 1000 );
                } else if( name == "magus_diamond_imbuement" || name == "technomancer_create_ups_connection" ||
                           name == "kelvinist_heat_food" || name == "animist_slow_food_rotting_spell" ) {
                    REQUIRE( subject );
                    const std::string flag = name == "magus_diamond_imbuement" ? "NO_REPAIR" :
                                             name == "technomancer_create_ups_connection" ? "USE_UPS" :
                                             name == "kelvinist_heat_food" ? "HOT" : "IRRADIATED";
                    CHECK( subject->has_flag( flag_id( flag ) ) );
                }
            }
            CHECK_FALSE( spell_cast_ready( caster.activity ) );
            CHECK( std::count( recorded.success.begin(), recorded.success.end(),
                               std::make_pair( caster.getID(), id ) ) == 1 );
            CHECK( other.pos_abs() == other_pos );
            if( name.find( "mana_upgrade_" ) == 0 ) {
                CHECK_FALSE( caster.crafting_inventory( caster.pos_bub(), 0, false ).has_charges(
                                 itype_id( "mercury" ), 1 ) );
            }
            if( name == "biomancer_caustic_aura_plus" ) {
                CHECK( caster.has_effect( efftype_id( "effect_biomancer_aura_caustic" ) ) );
            }
        }
    }
}

TEST_CASE( "magiclysm_visuals_are_local_and_sent_once_to_visible_peers", "[.][mp_magiclysm][magic_fx]" )
{
    using namespace fp3d_multiplayer;
    namespace fx = fp3d_spell_fx;
    const bool remote = GENERATE( false, true );
    const bool host_effects = GENERATE( false, true );
    CAPTURE( remote, host_effects );
    const isolated_spell_world world;
    clear_map();
    clear_avatar();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    avatar observer;
    const tripoint_bub_ms site( 65, 65, 0 );
    const auto flank = site + point( 0, -3 );
    prepare_mage( host, remote ? flank : site );
    prepare_mage( guest, remote ? site : flank );
    observer.set_body();
    observer.normalize();
    observer.setID( character_id( 81009 ) );
    observer.setpos( here, site + point( 0, 3 ) );
    observer.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, observer, 0 ) );
    const on_out_of_scope leave( [&] {
        fx::reset();
        sim.detach_guest( player_id{ 3 } );
        sim.detach_guest( player_id{ 2 } );
    } );
    fx::reset();
    const auto base = creature_frame::capture( observer, 1 );
    const auto own = creature_frame::capture( guest, 1 );
    const spell missile( spell_id( "magic_missile" ) );
    const auto tile = site + point( 4, 0 );
    const auto origin = here.get_abs( site );
    const auto target = here.get_abs( tile );
    const auto rng = rng_get_engine();
    {
        const override_option playback( "FP3D_SPELL_EFFECTS", host_effects ? "true" : "false" );
        const override_option no_bullets( "ANIMATION_PROJECTILES", "false" );
        fx::cast( missile, remote ? guest : host, tile );
        REQUIRE( fx::local.size() == ( host_effects ? 1 : 0 ) );
        if( host_effects ) {
            CHECK( fx::local.front().from == origin );
            CHECK( fx::local.front().to == target );
        }
    }
    CHECK( bool( rng == rng_get_engine() ) );
    const auto frame = creature_frame::capture( observer, 2, &base );
    const auto other = creature_frame::capture( guest, 2, &own );
    REQUIRE( frame.spell_effects.size() == 1 );
    REQUIRE( other.spell_effects.size() == 1 );
    CHECK( frame.encode( {} ).find( "spell_fx" ) == std::string::npos );
    CHECK( creature_frame::capture( guest, 3, &other ).encode( other ).find( "spell_fx" ) == std::string::npos );
    for( const bool playback : { false, true } ) {
        const override_option opt( "FP3D_SPELL_EFFECTS", playback ? "true" : "false" );
        peer_view client;
        REQUIRE( client.apply_creatures( base.encode( {} ) ) );
        auto corrupt = frame;
        corrupt.spell_effects.front().radius = fx::max_radius + 1;
        CHECK_FALSE( client.apply_creatures( corrupt.encode( base ) ) );
        const auto wire = frame.encode( base );
        REQUIRE( client.apply_creatures( wire ) );
        CHECK_FALSE( client.apply_creatures( wire ) );
        REQUIRE( client.spell_effects.size() == ( playback ? 1 : 0 ) );
        CHECK( client.projectiles.empty() );
        CHECK_FALSE( client.visible_spell_overlay() );
        if( playback ) {
            const auto &seen = client.spell_effects.front();
            CHECK( seen.from == origin );
            CHECK( seen.to == target );
            CHECK( seen.color == fx::element::arcane );
            CHECK( seen.shape == fx::form::bolt );
            CHECK_FALSE( fx::witnessed( seen, [&]( const auto &p ) { return p != target; } ) );
            const auto obscured = fx::witnessed( seen, [&]( const auto &p ) {
                return p != origin + point::east;
            } );
            REQUIRE( obscured );
            CHECK( obscured->from == target );
            CHECK( obscured->shape == fx::form::burst );
        }
    }
}

TEST_CASE( "magiclysm_attribute_effect_frames", "[.][mp_magiclysm][magic_fx]" )
{
    namespace fx = fp3d_spell_fx;
    const isolated_spell_world world;
    clear_map();
    clear_avatar();
    auto &mage = get_avatar();
    prepare_mage( mage, tripoint_bub_ms( 64, 65, 0 ) );
    const std::pair<const char *, fx::element> samples[] = {
        { "magic_missile", fx::element::arcane }, { "fireball", fx::element::fire },
        { "lightning_bolt", fx::element::electric }, { "cone_cold", fx::element::ice },
        { "bio_acidicspray", fx::element::acid }, { "light_healing", fx::element::healing }
    };
    SDL_Surface *surface = SDL_CreateSurface( 480, 240, SDL_PIXELFORMAT_RGBA32 );
    REQUIRE( surface );
    const on_out_of_scope free_surface( [&] { SDL_DestroySurface( surface ); } );
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer( surface );
    REQUIRE( renderer );
    const on_out_of_scope free_renderer( [&] { SDL_DestroyRenderer( renderer ); } );
    REQUIRE( SDL_SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND ) );
    const override_option playback( "FP3D_SPELL_EFFECTS", "true" );
    const auto packs = get_options().get_option( "TILES" ).getItems();
    REQUIRE_FALSE( packs.empty() );
    for( const auto &entry : packs ) {
        const override_option pack( "TILES", entry.first );
        CAPTURE( entry.first );
        REQUIRE( get_option<std::string>( "TILES" ) == entry.first );
        const auto origin = mage.pos_abs();
        const auto dest = origin + point( 7, 0 );
        fx::queue events{ { origin, dest, fx::element::arcane, fx::form::bolt, 0, 0, fx::clock::now() - 350ms } };
        SDL_SetRenderDrawColor( renderer, 0, 0, 0, 255 );
        SDL_RenderClear( renderer );
        fx::draw( events, renderer, nullptr, { 0, 0, 480, 240 }, 0,
        [&]( const tripoint_abs_ms &p, float ) {
            return SDL_FPoint{ p == dest ? 380.f : 100.f, 120.f };
        }, []( const auto & ) { return true; }, 40.f );
        SDL_RenderPresent( renderer );
        SDL_Color c{};
        REQUIRE( SDL_ReadSurfacePixel( surface, 380, 120, &c.r, &c.g, &c.b, &c.a ) );
        CHECK( c.b > 0 );
    }
    std::cout << "spell-fx tileset settings checked: " << packs.size() << std::endl;
    const char *out = std::getenv( "CDDA_SPELL_FX_DIR" );
    for( const auto &[id, color] : samples ) {
        CAPTURE( id );
        const spell_id spell_name( id );
        REQUIRE( spell_name.is_valid() );
        const spell sp( spell_name );
        const bool self = color == fx::element::healing;
        const auto target = mage.pos_abs() + point( self ? 0 : 7, 0 );
        const auto rng = rng_get_engine();
        const auto effect = fx::describe( sp, mage, target );
        CHECK( color == effect.color );
        SDL_Texture *scene = nullptr;
        if( out ) {
            scene = IMG_LoadTexture( renderer, ( std::string( out ) + ( self ? "/self.png" : "/cast.png" ) ).c_str() );
            REQUIRE( scene );
        }
        const on_out_of_scope free_scene( [&] { if( scene ) { SDL_DestroyTexture( scene ); } } );
        std::vector<SDL_Vertex> mesh;
        const SDL_FPoint start{ self ? 240.f : 100.f, 120.f };
        const SDL_FPoint end{ self ? 240.f : 380.f, 120.f };
        for( int frame = 0; frame < 36; ++frame ) {
            mesh.clear();
            fx::paint( mesh, effect, ( frame - 3 ) * 33.333f, start, end, 40.f );
            CHECK( mesh.size() % 3 == 0 );
            CHECK( mesh.size() < 5000 );
            if( frame == 0 || frame == 35 ) {
                CHECK( mesh.empty() );
            } else if( frame == 8 || frame == 15 ) {
                CHECK_FALSE( mesh.empty() );
            }
            if( out || frame == 8 ) {
                SDL_SetRenderDrawColor( renderer, 15, 21, 33, 255 );
                SDL_RenderClear( renderer );
                if( scene ) {
                    SDL_RenderTexture( renderer, scene, nullptr, nullptr );
                }
                if( !mesh.empty() ) {
                    REQUIRE( SDL_RenderGeometry( renderer, nullptr, mesh.data(), static_cast<int>( mesh.size() ),
                                                 nullptr, 0 ) );
                }
                SDL_RenderPresent( renderer );
                if( out ) {
                    const auto file = std::string( out ) + "/" + id + std::to_string( 100 + frame ) + ".png";
                    REQUIRE( IMG_SavePNG( surface, file.c_str() ) );
                }
            }
        }
        CHECK( bool( rng == rng_get_engine() ) );
    }
}

#endif
