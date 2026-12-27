#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)

#include <algorithm>
#include <chrono>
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
#include "fp3d_spell_preview.h"
#include "fp3d_peer_view.h"
#include "fp3d_spell_mode.h"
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
        // Scripted item / branch pickers, blood payments and destination
        // lists require a human locally. The guest can use an actual offer.
        const bool picker = name == "animist_slow_food_rotting_spell" ||
                            name == "earthshaper_repair_metal_stone" || name == "kelvinist_heat_food" ||
                            name == "magus_diamond_imbuement" || name == "technomancer_create_ups_connection" ||
                            name == "druid_disinfectant" || name == "druid_summon_brambles" ||
                            name == "eshaper_spawn_tools";
        if( !remote_cast && ( picker || effect == "translocate" ||
                              spell( id ).energy_source() == magic_energy_type::hp ) ) {
            continue;
        }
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
                caster.set_wielded_item( item( itype_id( "longsword" ) ) );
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
            caster.magic->set_mana( 30000 );
            caster.set_stamina( caster.get_stamina_max() );
            CAPTURE( range, self, random, caster.get_stamina(), known.energy_cost( caster ),
                     caster.is_armed(), caster.has_quality( quality_id( "CUT" ) ) );
            REQUIRE( known.can_cast( caster ) );
            REQUIRE( known.spell_fail( caster ) == 0.0f );
            if( ( target && *target != origin ) || name == "cause_rot" ) {
                const auto center = here.get_abs( target.value_or( origin ) );
                const auto aim = fp3d_spell_mode::footprint( caster, known, center );
                REQUIRE( aim.valid );
                if( name == "cause_rot" ) {
                    REQUIRE( aim.area.size() > 4096 );
                }
                if( name == "cause_rot" && remote_cast ) {
                    using namespace fp3d_multiplayer;
                    restore_on_out_of_scope selection( fp3d_spell_mode::selected );
                    fp3d_spell_mode::selected.reset();
                    peer_map authority;
                    authority.version = 1;
                    authority.self_spells = { name };
                    authority.cells[{ center.x(), center.y() }] = { "t_grass", "", "" };
                    std::set<tripoint_abs_ms> expected( aim.area.begin(), aim.area.end() );
                    for( const auto &p : expected ) {
                        authority.cells[{ p.x(), p.y() }] = { "t_grass", "", "" };
                    }
                    const auto hidden = center + point( 2, 0 );
                    const auto memory = center + point( -2, 0 );
                    REQUIRE( expected.erase( hidden ) );
                    REQUIRE( expected.erase( memory ) );
                    authority.cells.erase( { hidden.x(), hidden.y() } );
                    authority.cells.at( { memory.x(), memory.y() } ).remembered = true;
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
                    REQUIRE( response.find( "\"runs\"" ) != std::string::npos );
                    CHECK( response.size() < aim.area.size() );
                    screen.receive_inventory( response );
                    const auto *shown = screen.visible_spell_overlay();
                    REQUIRE( shown );
                    const std::set<tripoint_abs_ms> received( shown->area.begin(), shown->area.end() );
                    CHECK( received.size() == expected.size() );
                    CHECK( std::equal( expected.begin(), expected.end(), received.begin(), received.end() ) );
                }
            }
            spell_outcome recorded;
            get_event_bus().subscribe( &recorded );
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
            caster.activity.realtime_work_id = 677;
            caster.activity.moves_left = 0;
            if( const auto offer = remote_cast ? offer_spell_payment( caster ) : nullptr ) {
                REQUIRE_FALSE( offer->groups.empty() );
                REQUIRE( answer_spell_payment( caster, *offer, std::vector<int>( offer->groups.size(), 1 ) ) );
            } else if( !remote_cast && known.has_components() ) {
                // Supply one valid option per group. Run the normal live selector
                // and fail if it ever needs an interactive tick.
                modal_input_state menu;
                menu.idle = [] {
                    FAIL( "Unexpected interactive prompt" );
                    return false;
                };
                auto previous = exchange_modal_input( std::move( menu ) );
                const on_out_of_scope restore_menu( [&] {
                    exchange_modal_input( std::move( previous ) );
                } );
                finish_spell_cast( caster );
            } else {
                finish_spell_cast( caster );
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

#endif
