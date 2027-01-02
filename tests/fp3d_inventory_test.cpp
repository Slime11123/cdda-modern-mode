#include "fp3d_inventory.h"
#include <cstdio>
#include "cata_utility.h"
#include "fp3d_vehicle_tile.h"
#include <cmath>
#include "fp3d_drink.h"
#include "realtime_creature_progress.h"
#include "realtime_attack_style.h"
#include "realtime_attack_actor.h"
#include "monstergenerator.h"
#include "fp3d_attack_bar.h"
#include "fp3d_creature_motion.h"
#include "fp3d_evolution.h"
#include "fp3d_placement.h"
#include "fp3d_hotbar.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_inventory_menu.h"
#include "fp3d_pickup_preferences.h"
#include "options_helpers.h"
#include "options.h"
#include "fp3d_dialogue_pages.h"
#include "fp3d_guest_diary.h"
#include "filesystem.h"
#include "fp3d_ui_language.h"
#include "realtime_item_work.h"
#include "realtime_work_display.h"
#include "fp3d_hud.h"
#include "fp3d_realtime_approach.h"
#include "activity_actor_definitions.h"
#include "recipe_dictionary.h"
#include "recipe.h"
#include "worldfactory.h"
#include "fp3d_crafting.h"
#include "fp3d_construction.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include "json.h"
#include "json_loader.h"
#include "item_pocket.h"
#include "itype.h"
#include "field_type.h"
#include "iuse_actor.h"
#include "iuse.h"
#include "activity_handlers.h"
#include "avatar.h"
#include "cata_catch.h"
#include "cata_imgui.h"
#include "clzones.h"
#include "construction.h"
#include "fp3d_peer_view.h"
#include "fp3d_identity.h"
#include "fp3d_color_settings.h"
#include "fp3d_multiplayer_characters.h"
#include "path_info.h"
#include "profession.h"
#include "scenario.h"
#include <filesystem>
#include "bionics.h"
#include "calendar.h"
#include "character_martial_arts.h"
#include "mission.h"
#include "computer.h"
#include "computer_session.h"
#include "mission_companion.h"
#include "relic.h"
#include "magic.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "debug.h"
#include "flag.h"
#include "faction.h"
#include "faction_reports.h"
#include "basecamp.h"
#include "mtype.h"
#include "game.h"
#include "inventory.h"
#include "item.h"
#include "item_info_viewer.h"
#include "map.h"
#include "mapdata.h"
#include "panels.h"
#include "translations.h"
#include "widget.h"
#include "map_helpers.h"
#include "map_iterator.h"
#include "monster.h"
#include "diary.h"
#include "kill_tracker.h"
#include "event.h"
#include "event_bus.h"
#include "npc.h"
#include "skill.h"
#include "npc_orders.h"
#include "realtime_messages.h"
#include "output.h"
#include "overmapbuffer.h"
#include "overmap.h"
#include "overmap_sight.h"
#include "map_extras.h"
#include "realtime_survey.h"
#include "omdata.h"
#include "player_helpers.h"
#include "realtime_player_simulation.h"
#include "realtime_scheduler.h"
#include "realtime_vehicle.h"
#include "rng.h"
#include "scent_map.h"
#include "submap.h"
#include "text_snippets.h"
#include "timed_event.h"
#include "type_id.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "veh_type.h"
#include "vpart_position.h"
#include "units.h"
#include "weather.h"

TEST_CASE( "guest_menu_visibility_does_not_grant_permission", "[guest_menu]" )
{
    using namespace fp3d_multiplayer;
    using detail = inventory_snapshot::detail;
    const auto check = []( const std::string &type, int action ) {
        CAPTURE( type, action );
        detail row{};
        row.sprite = type;
        const inventory_menu blocked( row );
        CHECK( ( blocked.visible & action ) == action );
        CHECK_FALSE( blocked.enabled & action );
        row.actions = action;
        const inventory_menu ready( row );
        CHECK( ( ready.visible & action ) == action );
        CHECK( ( ready.enabled & action ) == action );
    };
    check( "smart_phone_locked", detail::disassemble );
    check( "smart_phone", detail::play );
    check( "water_clean", detail::drink );
    check( "aspirin", detail::dose );
    check( "corpse", detail::pulp | detail::butcher_mask );
    check( "hatchet", detail::trees_zone | detail::planks_zone );
    detail row{};
    row.sprite = "rock";
    CHECK_FALSE( inventory_menu( row ).visible & ( detail::pulp | detail::food | detail::study ) );
    row.sprite = "unknown_mod_item";
    row.actions = detail::read;
    CHECK( inventory_menu( row ).visible == detail::read );
}

TEST_CASE( "pickup_container_defaults_are_local_and_respect_manual_choices", "[pickup_expand]" )
{
    using namespace fp3d_pickup_preferences;
    auto &manager = get_options();
    const bool initial = get_option<bool>( option );
    const on_out_of_scope restore( [&]() {
        manager.get_option( option ).setValue( std::string( initial ? "true" : "false" ) );
        manager.save();
    } );
    for( bool enabled : { false, true } ) {
        manager.get_option( option ).setValue( std::string( enabled ? "true" : "false" ) );
        REQUIRE( manager.save() );
        manager.get_option( option ).setValue( std::string( enabled ? "false" : "true" ) );
        manager.load();
        CHECK( get_option<bool>( option ) == enabled );
    }
    item bag( itype_id( "backpack" ) );
    fp3d_multiplayer::inventory_snapshot guest;
    for( bool enabled : { false, true } ) {
        CAPTURE( enabled );
        override_option pref( option, enabled ? "true" : "false" );
        CHECK( expanded( true, bag ) == enabled );
        CHECK( expanded( true, guest, 12 ) == enabled );
        CHECK_FALSE( expanded( false, bag ) );
        CHECK_FALSE( expanded( false, guest, 12 ) );
        CHECK( guest.tree_pending.empty() );
        CHECK_FALSE( bag.has_var( tree_key ) );
    }
    bag.set_var( tree_key, std::string( "0" ) );
    guest.expand( 12, -1, true );
    for( bool enabled : { false, true } ) {
        override_option pref( option, enabled ? "true" : "false" );
        CHECK_FALSE( expanded( true, bag ) );
        CHECK( expanded( true, guest, 12 ) );
        CHECK( expanded( true, guest, 13 ) == enabled );
    }
}

TEST_CASE( "realtime_walking_and_waiting_do_not_publish_action_bars", "[creature_bar]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    auto &zombie = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 70, 65, 0 ) );
    // A random vocalization spends a full action and can legitimately show recovery.
    // Isolate walking and waiting while leaving attacks enabled.
    zombie.disable_special( "PARROT" );
    zombie.disable_special( "PARROT_AT_DANGER" );
    zombie.realtime_next_decision = 250ms;
    host.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const auto start = zombie.pos_abs();
    for( int tick = 1; tick <= 40; ++tick ) {
        sim.step( 50ms, {} );
        CHECK_FALSE( creature_progress::get( zombie.realtime_entity_id() ) );
    }
    CHECK( zombie.pos_abs() != start );
}

TEST_CASE( "realtime_creature_progress_reaches_the_observer", "[creature_bar]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    auto &zombie = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 66, 65, 0 ) );
    host.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    peer_view client;
    creature_frame previous;
    for( int tick = 1; tick <= 40; ++tick ) {
        sim.step( 50ms, {} );
        const auto id = zombie.realtime_entity_id();
        const auto local = creature_progress::get( id );
        if( !local ) {
            continue;
        }
        const auto frame = creature_frame::capture( host, tick );
        REQUIRE( client.apply_creatures( frame.encode( previous ) ) );
        REQUIRE( client.creatures.count( id ) );
        const auto remote = client.creatures.at( id ).action_progress;
        REQUIRE( remote );
        CHECK( std::abs( *remote - *local ) <= .0051f );
        if( previous.tick ) {
            CHECK( frame.rows.at( id ) != previous.rows.at( id ) );
            creature_progress::begin_step( zombie.realtime_next_decision );
            const auto idle = creature_frame::capture( host, tick + 1 );
            REQUIRE( client.apply_creatures( idle.encode( frame ) ) );
            CHECK_FALSE( client.creatures.at( id ).action_progress );
            return;
        }
        previous = frame;
    }
    FAIL( "No two active simulation steps were observed" );
}

TEST_CASE( "destruction_particles_follow_real_breaks_and_each_observer", "[mp_debris]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81574 ) );
    guest.name = "Builder";
    tripoint_bub_ms p( 65, 65, 0 );
    host.setpos( here, p + tripoint::west );
    guest.setpos( here, p + tripoint::east );
    const int mode = GENERATE( 0, 1, 2, 3, 4 );
    CAPTURE( mode );
    const bool host_on = mode != 2;
    const bool guest_on = mode != 1;
    const override_option rattle( "FP3D_2D_DOOR_SHAKE", host_on ? "false" : "true" );
    const override_option preference( "FP3D_2D_DEBRIS", host_on ? "true" : "false" );
    if( mode == 4 ) {
        guest.setpos( here, tripoint_bub_ms( 69, 65, 0 ) );
        here.ter_set( tripoint_bub_ms( 67, 65, 0 ), ter_str_id( "t_wall" ) );
    }
    const bool furniture = mode == 3;
    const std::string id = furniture ? "f_bookcase" : "t_door_c";
    here.ter_set( p, ter_str_id( "t_door_o" ) );
    here.ter_set( p, ter_str_id( furniture ? "t_floor" : id ) );
    if( furniture ) {
        here.furn_set( p, furn_str_id( id ) );
    }
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope leave( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    fp3d_debris::reset();
    here.bash( p, 0, true );
    REQUIRE( fp3d_debris::local.empty() );
    const auto before = creature_frame::capture( guest, 1 );
    REQUIRE( before.debris.empty() );
    peer_view client;
    REQUIRE( client.apply_creatures( before.encode( {} ) ) );
    avatar &attacker = mode == 2 || mode == 3 ? guest : host;
    // A weak hit must move only the intact door. The two effect switches are independent.
    here.bash( p, 1, true );
    const auto strike = creature_frame::capture( guest, 2 );
    const bool saw_door = mode && mode != 4 && !furniture;
    REQUIRE( strike.debris.size() == ( saw_door ? 1U : 0U ) );
    REQUIRE( fp3d_debris::local.size() == ( mode == 2 ? 1U : 0U ) );
    {
        const override_option local_shake( "FP3D_2D_DOOR_SHAKE", guest_on ? "false" : "true" );
        REQUIRE( client.apply_creatures( strike.encode( before ) ) );
        REQUIRE( client.debris.size() == ( mode == 1 ? 1U : 0U ) );
        if( mode == 1 ) {
            const auto &fx = client.debris.front();
            REQUIRE( fx.shake );
            const auto start = fx.created;
            const auto motion = fp3d_debris::prepare( client.debris, start + 30ms, 48.f );
            CHECK( fp3d_debris::shift( motion, here.get_abs( p ), id ) == 3 );
            CHECK( fp3d_debris::shift( motion, here.get_abs( p ), "t_door_o" ) == 0 );
            CHECK( fp3d_debris::shift( motion, here.get_abs( p ) + tripoint::east, id ) == 0 );
            CHECK( fp3d_debris::prepare( client.debris, start + 240ms, 48.f ).empty() );
        }
    }
    fp3d_debris::local.clear();
    attacker.set_wielded_item( item( itype_id( "hammer_sledge" ) ) );
    attacker.set_str_bonus( 150 );
    attacker.set_moves( 100 );
    REQUIRE( attacker.smash( p ).did_smash );
    REQUIRE( ( furniture ? here.furn( p ).id().str() : here.ter( p ).id().str() ) != id );
    const auto after = creature_frame::capture( guest, 3, &strike );
    CHECK( fp3d_debris::local.size() == ( host_on ? 1U : 0U ) );
    if( host_on ) {
        REQUIRE_FALSE( fp3d_debris::local.empty() );
        CHECK( fp3d_debris::local.front().tile == id );
        CHECK( fp3d_debris::local.front().pos == here.get_abs( p ) );
    }
    const bool witnessed = mode && mode != 4;
    CHECK( after.debris.size() == ( witnessed ? 1U : 0U ) );
    const override_option remote( "FP3D_2D_DEBRIS", guest_on ? "true" : "false" );
    REQUIRE( client.apply_creatures( after.encode( strike ) ) );
    const size_t expected = guest_on && witnessed ? 1U : 0U;
    REQUIRE( client.debris.size() == expected );
    if( expected ) {
        CHECK( client.debris.front().tile == id );
        CHECK( client.debris.front().pos == here.get_abs( p ) );
    }
    const auto next = creature_frame::capture( guest, 4 );
    REQUIRE( client.apply_creatures( next.encode( after ) ) );
    CHECK( client.debris.size() == expected );
    peer_view late;
    REQUIRE( late.apply_creatures( next.encode( {} ) ) );
    CHECK( late.debris.empty() );
}

TEST_CASE( "debris_limit_coalescing_and_expiry", "[mp_debris]" )
{
    using namespace std::chrono_literals;
    const auto now = fp3d_debris::clock::now();
    fp3d_debris::queue events;
    for( int i = 0; i < 100; ++i ) {
        const tripoint_abs_ms p( i, 10, 0 );
        fp3d_debris::append( events, { p, "t_door_c", 0, now } );
        fp3d_debris::append( events, { p, "t_door_b", 0, now } );
    }
    REQUIRE( events.size() == fp3d_debris::limit );
    CHECK( events.back().tile == "t_door_c" );
    fp3d_debris::expire( events, now + 720ms );
    CHECK( events.empty() );
}

TEST_CASE( "modern_creature_animation_has_one_preference_and_auto_melee_is_opt_in", "[auto_melee]" )
{
    CHECK( get_options().get_option( "FP3D_REALTIME_AUTO_ATTACK" ).getDefaultValue() == "false" );
    CHECK( get_options().get_option( "FP3D_CREATURE_ANIMATION" ).getDefaultValue() == "false" );
    const override_option off( "FP3D_CREATURE_ANIMATION", "false" );
    const override_option combat( "FP3D_REALTIME_AUTO_ATTACK", "false" );
    const JsonArray legacy = json_loader::from_string( R"([
        {"name":"FP3D_MONSTER_FALL","value":"false"},
        {"name":"FP3D_CREATURE_ANIMATION","value":"true"},
        {"name":"FP3D_CREATURE_ATTACK_ANIMATION","value":"false"},
        {"name":"FP3D_REALTIME_AUTO_ATTACK","value":"true"}
    ])" );
    get_options().deserialize( legacy );
    CHECK( get_option<bool>( "FP3D_CREATURE_ANIMATION" ) );
    CHECK( get_option<bool>( "FP3D_REALTIME_AUTO_ATTACK" ) );
    for( const char *old : { "FP3D_CREATURE_ATTACK_ANIMATION", "FP3D_MONSTER_FALL",
                             "FP3D_MONSTER_DEATH", "FP3D_CORPSE_REVIVAL", "FP3D_MONSTER_EVOLUTION" } ) {
        CAPTURE( old );
        CHECK_FALSE( has_option( old ) );
    }
}

TEST_CASE( "auto_melee_fast_channel_preserves_brake_and_reports_every_transition", "[auto_melee]" )
{
    using namespace fp3d_net;
    fp3d_multiplayer::peer_view view;
    held_motion held{ 7, 12, -1, 1, 0, false, -31.5 };
    for( bool brake : { false, true } ) {
        held.brake = brake;
        for( bool attack : { false, true } ) {
            held.auto_melee = attack;
            auto packet = encode_input( held );
            REQUIRE( packet.size() == 22 );
            const auto decoded = decode_input( packet );
            REQUIRE( decoded );
            CHECK( decoded->brake == brake );
            CHECK( decoded->auto_melee == attack );
            view.last_held = *decoded;
            CHECK_FALSE( view.input_changed( held, false, false ) );
            held.auto_melee = !attack;
            CHECK( view.input_changed( held, false, false ) );
            packet[19] = 4;
            CHECK_FALSE( decode_input( packet ) );
        }
    }
}

TEST_CASE( "auto_melee_uses_each_characters_own_visible_hostile_and_deadline", "[auto_melee]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    const int role = GENERATE( 0, 1, 2 ); // solo, host, guest
    CAPTURE( role );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87456 ) );
    const tripoint_bub_ms site( 65, 65, 0 );
    const auto other = site + point( -5, 0 );
    host.setpos( here, role == 2 ? other : site );
    guest.setpos( here, role == 2 ? site : other );
    avatar &actor = role == 2 ? guest : host;
    const auto zombie_at = []( const tripoint_bub_ms &p ) -> monster & {
        monster &z = spawn_test_monster( "mon_zombie", p );
        z.set_moves( -10000 );
        z.add_effect( efftype_id( "tied" ), 5_minutes );
        return z;
    };
    monster &z = zombie_at( site + point::south );
    if( role ) {
        zombie_at( other + point::south );
    }
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const player_id local{ 1 }, remote{ 2 };
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), local, 30 );
    if( role ) {
        REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    }
    player_command cmd;
    const auto step = [&]() {
        ++cmd.sequence;
        sim.step( 50ms, { { role == 2 ? remote : local, cmd } } );
    };
    const auto progress = [&]() {
        return role == 2 ? sim.guest_attack_progress( remote ) : sim.local_attack_progress();
    };
    step();
    REQUIRE_FALSE( progress() );
    REQUIRE( actor.sees( here, z ) );
    REQUIRE( actor.attitude_to( z ) == Creature::Attitude::HOSTILE );
    actor.recoil = 0;
    cmd.combat.auto_melee = true;
    SECTION( "an enemy behind the previous attack bearing triggers only this actor" ) {
        step();
        REQUIRE( progress() );
        CHECK( actor.recoil > 0 );
        if( role ) {
            CHECK_FALSE( ( role == 2 ? sim.local_attack_progress() : sim.guest_attack_progress( remote ) ) );
        }
        actor.recoil = 0;
        step();
        CHECK( actor.recoil == 0 );
        REQUIRE( progress() );
        CHECK( *progress() > 0.f );
    }
    SECTION( "no swing or cooldown on a friendly creature" ) {
        z.friendly = -1;
        step();
        CHECK_FALSE( progress() );
        CHECK( actor.recoil == 0 );
        z.friendly = 0;
        step();
        CHECK( progress() );
    }
    SECTION( "a neutral creature nearby and an enemy out of reach do not trigger a swing" ) {
        z.anger = 0;
        REQUIRE( actor.attitude_to( z ) == Creature::Attitude::NEUTRAL );
        zombie_at( site + point( 0, 4 ) );
        step();
        CHECK_FALSE( progress() );
        CHECK( actor.recoil == 0 );
    }
    SECTION( "a guest whose input timed out must not attack" ) {
        if( role == 2 ) {
            z.friendly = -1;
            step();
            for( int i = 0; i < 10; ++i ) {
                sim.step( 50ms, {} );
            }
            z.friendly = 0;
            sim.step( 50ms, {} );
            CHECK_FALSE( progress() );
            step();
            CHECK( progress() );
        }
    }
    SECTION( "an obstructed target cannot be hit" ) {
        here.ter_set( site + point::south, ter_id( "t_wall" ) );
        here.build_map_cache( 0, true );
        step();
        CHECK_FALSE( progress() );
        CHECK( actor.recoil == 0 );
    }
    SECTION( "manual aim and cancel take priority" ) {
        cmd.combat.aim_held = true;
        step();
        CHECK_FALSE( progress() );
        cmd.combat.aim_held = false;
        cmd.combat.cancel_pressed = true;
        step();
        CHECK_FALSE( progress() );
        cmd.combat = {};
        step();
        CHECK_FALSE( progress() );
    }
    SECTION( "a loaded firearm is left alone" ) {
        item gun( itype_id( "glock_19" ) );
        gun.ammo_set( itype_id( "9mm" ), 10 );
        actor.set_wielded_item( gun );
        step();
        CHECK_FALSE( progress() );
        CHECK( actor.get_wielded_item()->ammo_remaining() == 10 );
    }
}

TEST_CASE( "live_evolution_requires_a_witness_and_a_changed_appearance", "[monster_evolution]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    const int mode = GENERATE( 0, 1, 2, 3 );
    CAPTURE( mode );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87402 ) );
    guest.name = "Observer";
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 63, 0 ) );
    const override_option evo( "EVOLUTION_INVERSE_MULTIPLIER", "1.0" );
    const override_option enabled( "FP3D_CREATURE_ANIMATION", mode == 2 ? "false" : "true" );
    auto &z = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 69, 65, 0 ) );
    auto &master = spawn_test_monster( "mon_zombie_master", tripoint_bub_ms( 70, 65, 0 ) );
    master.set_special( "UPGRADE", 1000 );
    z.allow_upgrade();
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope cleanup( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    peer_view client;
    creature_frame prev;
    const auto &viewer = mode ? guest : host;
    for( int tick = 1; tick <= 180; ++tick ) {
        if( tick == 21 && mode != 3 ) {
            master.set_special( "UPGRADE", 0 );
        }
        sim.step( 25ms, {} );
        const auto id = z.realtime_entity_id();
        REQUIRE( id );
        const auto snap = creature_frame::capture( viewer, tick );
        const override_option receiving( "FP3D_CREATURE_ANIMATION", mode == 1 ? "false" : "true" );
        REQUIRE( client.apply_creatures( snap.encode( prev ) ) );
        REQUIRE( client.creatures.count( id ) );
        const auto &actor = client.creatures.at( id );
        const std::string name = actor.layers.front();
        REQUIRE( host.sees( here, z ) );
        REQUIRE( name == z.type->id.str() );
        const auto *local = evolution::lookup( id, name, true );
        if( name == "mon_zombie" ) {
            REQUIRE_FALSE( local );
            REQUIRE_FALSE( actor.evolving );
            prev = snap;
            continue;
        }
        REQUIRE( tick > 20 );
        REQUIRE( mode != 3 );
        CHECK_FALSE( master.special_available( "UPGRADE" ) );
        CAPTURE( snap.rows.at( id ), local != nullptr, evolution::lookup( id, name, false ) != nullptr );
        REQUIRE( actor.evolving );
        CHECK( actor.evolution.from == ( mode == 1 ? "" : "mon_zombie" ) );
        CHECK( ( local != nullptr ) == ( mode != 2 ) );
        if( local ) {
            CHECK( local->from == "mon_zombie" );
            CHECK( local->frame( local->start ) == evolution::first );
            CHECK( local->frame( local->start + evolution::duration ) == -1 );
        }
        // A new viewer receiving exactly the same state never learns the old form.
        peer_view late;
        REQUIRE( late.apply_creatures( snap.encode( {} ) ) );
        CHECK( late.creatures.at( id ).evolution.from.empty() );
        const auto start = actor.evolution.start;
        const auto repeated = creature_frame::capture( viewer, tick + 1 );
        REQUIRE( client.apply_creatures( repeated.encode( snap ) ) );
        CHECK( client.creatures.at( id ).evolution.start == start );
        evolution::clear();
        CHECK_FALSE( evolution::lookup( id, name, false ) );
        return;
    }
    CHECK( mode == 3 );
}

TEST_CASE( "evolution_mesh_keeps_both_native_endpoints", "[monster_evolution]" )
{
    namespace e = fp3d_evolution;
    const auto a = fp3d_creature_attack::trace( 32, 32, 0, []( int x, int y ) {
        return x > 11 && x < 23 && y >= 4;
    } );
    const auto b = fp3d_creature_attack::trace( 64, 80, 0, []( int x, int y ) {
        return x > 12 && x < 56 && y >= 17;
    } );
    const bool left = GENERATE( false, true );
    bool mixed = false;
    for( int t = 0; t < realtime::evolution::steps; ++t ) {
        const auto pose = e::draw( { a, { 0, 0, 32, 32 } }, { b, { -16, -48, 64, 80 } },
                                   realtime::evolution::first + t );
        const auto &src = pose.parts[0], &dst = pose.parts[1];
        CHECK_FALSE( ( src.strips.empty() && dst.strips.empty() ) );
        mixed |= !src.strips.empty() && !dst.strips.empty();
        if( t == 0 || t == realtime::evolution::steps - 1 ) {
            REQUIRE( pose.parts[t == 0].strips.empty() );
            REQUIRE( pose.parts[t != 0].strips.size() == 1 );
            pose.parts[t != 0].mesh( left, []( float u, float v, float x, float y ) {
                CHECK( u == x );
                CHECK( v == y );
            } );
        }
    }
    CHECK( mixed );
}

TEST_CASE( "monster_death_uses_witnessed_authority_and_local_settings", "[monster_life]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    const int mode = GENERATE( 0, 1, 2 );
    CAPTURE( mode );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87632 ) );
    guest.name = "Observer";
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 66, 0 ) );
    auto &body = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 68, 65, 0 ) );
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope cleanup( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    const override_option enabled( "FP3D_CREATURE_ANIMATION", mode == 2 ? "false" : "true" );
    sim.step( 50ms, {} );
    const avatar &viewer = mode ? guest : host;
    const auto id = body.realtime_entity_id();
    REQUIRE( id != 0 );
    const auto before = creature_frame::capture( viewer, 1 );
    peer_view client;
    REQUIRE( client.apply_creatures( before.encode( {} ) ) );
    REQUIRE( client.creatures.count( id ) );
    const auto where = body.pos_abs();
    body.set_hp( 0 );
    body.die( &here, &host );
    const auto after = creature_frame::capture( viewer, 2 );
    const auto delta = after.encode( before );
    CHECK( life::local.size() == ( mode == 2 ? 0U : 1U ) );
    REQUIRE_FALSE( after.rows.count( id ) );
    const override_option receiving( "FP3D_CREATURE_ANIMATION", mode == 2 ? "true" : "false" );
    REQUIRE( client.apply_creatures( delta ) );
    CHECK_FALSE( client.creatures.count( id ) );
    CHECK( client.collapses.size() == ( mode == 2 ? 1U : 0U ) );
    const auto &active = mode == 2 ? client.collapses : life::local;
    REQUIRE( active.size() == 1 );
    const auto &picture = active.front();
    CHECK( picture.position == where );
    CHECK( picture.entity == id );
    CHECK( picture.frame( picture.start ) == life::collapse );
    CHECK( picture.covers( where, "corpse_mon_zombie", picture.start + 350ms ) );
    CHECK_FALSE( picture.covers( where, "corpse_mon_dog", picture.start + 350ms ) );
    CHECK( picture.frame( picture.start + life::duration ) < 0 );
    peer_view late;
    REQUIRE( late.apply_creatures( after.encode( {} ) ) );
    CHECK( late.collapses.empty() );
}

TEST_CASE( "successful_corpse_revival_only_replaces_the_initial_knockdown", "[monster_life]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    avatar &host = get_avatar();
    map &here = get_map();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const tripoint_bub_ms at( 67, 65, 0 );
    host.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const bool new_game = g->new_game;
    on_out_of_scope restore_game( [new_game] { g->new_game = new_game; } );
    g->new_game = false;
    item corpse = item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn );
    REQUIRE_FALSE( g->revive_corpse( host.pos_bub( here ), corpse, 0 ) );
    CHECK( life::revived.empty() );
    REQUIRE( g->revive_corpse( at, corpse, 0 ) );
    auto *zombie = get_creature_tracker().creature_at<monster>( at );
    REQUIRE( zombie );
    CHECK( life::revived.count( zombie ) );
    const efftype_id down( "downed" );
    REQUIRE( zombie->has_effect( down ) );
    const int release = GENERATE( 0, 1, 2 );
    CAPTURE( release );
    const bool immediate = release == 1;
    const override_option revival( "FP3D_CREATURE_ANIMATION", "true" );
    if( immediate ) {
        zombie->remove_effect( down );
    } else if( release == 2 ) {
        // Simulate a delayed successful stand after a permanent hold.
        zombie->realtime_next_decision = 5s;
    } else {
        zombie->get_effect( down ).unpause_effect();
        zombie->set_value( "modern_down_ms", 2000.0 );
    }
    peer_view client;
    creature_frame previous;
    bool rising = false, hold = false, stood = false;
    for( int tick = 1; tick <= 150; ++tick ) {
        if( release == 2 && tick == 25 ) {
            REQUIRE( zombie->has_effect( down ) );
            zombie->remove_effect( down );
        }
        sim.step( 50ms, {} );
        const auto id = zombie->realtime_entity_id();
        REQUIRE( id != 0 );
        const auto frame = creature_frame::capture( host, tick );
        REQUIRE( client.apply_creatures( frame.encode( previous ) ) );
        REQUIRE( client.creatures.count( id ) );
        const int phase = client.creatures.at( id ).fall_frame;
        if( immediate ) {
            CHECK_FALSE( zombie->has_effect( down ) );
        }
        if( !zombie->has_effect( down ) && phase == -1 ) {
            CHECK_FALSE( life::revived.count( zombie ) );
            stood = true;
            break;
        }
        REQUIRE( phase == life::pose( zombie, id ) );
        REQUIRE( life::rising( phase ) );
        CHECK( life::select( phase, false, false ) == -1 );
        CHECK( life::select( phase, false, true ) == monster_fall::pose( id ) );
        CHECK( life::select( phase, true, false ) == phase );
        hold |= phase >= life::rise + 9 && phase <= life::rise + 11;
        rising |= phase >= life::rise + 23;
        previous = frame;
    }
    CHECK( hold );
    CHECK( rising );
    CHECK( stood );
    CHECK_FALSE( life::revived.count( zombie ) );
    zombie->add_effect( down, 2_turns );
    sim.step( 50ms, {} );
    CHECK_FALSE( life::rising( life::pose( zombie, zombie->realtime_entity_id() ) ) );
}

TEST_CASE( "monster_falls_use_the_local_tileset_and_skin", "[zombie_fall]" )
{
    using namespace fp3d_creature_walk;
    for( const auto pack : { "UNDEAD_PEOPLE_BASE", "UltimateCataclysm", "Chibi_Ultica", "Alternative Ultica" } ) {
        CHECK( supports_falls( pack ) );
    }
    CHECK_FALSE( supports_falls( "RetroDays" ) );
    for( const auto id : { "mon_zombie", "mon_zombie_dog", "mon_zombie_hulk" } ) {
        const int species = ultica_species( id );
        REQUIRE( species >= first_ultica );
        for( int v = species; v < first_ultica + static_cast<int>( std::size( ultica_poses ) ) &&
             movement_body( v ).id == id; ++v ) {
            for( const bool atlas : { false, true } ) {
                for( const bool mirror : { false, true } ) {
                    for( const int frame : { realtime::monster_fall::first, realtime::monster_fall::first +
                                             realtime::monster_fall::prone, realtime::monster_fall::last } ) {
                        int count = 0;
                        bool moved = false;
                        bool valid = true;
                        movement_mesh( v, frame, mirror, atlas, [&]( float u, float w, float x, float y ) {
                            ++count;
                            valid &= u >= -.0001f && w >= -.0001f && u <= 1.0001f && w <= 1.0001f;
                            moved |= u != x || w != y;
                        } );
                        CHECK( valid );
                        CHECK( count > 0 );
                        CHECK( moved == ( frame == realtime::monster_fall::first + realtime::monster_fall::prone ) );
                    }
                }
            }
        }
    }
}

TEST_CASE( "monster_falls_fit_the_authoritative_window", "[zombie_fall]" )
{
    using namespace std::chrono_literals;
    using namespace realtime::monster_fall;
    track renewed{ 0ms, 0ms };
    CHECK( renewed.advance( 0ms, 2000ms ) == first );
    const int rising = renewed.advance( 1700ms, 300ms );
    CHECK( rising > first + prone );
    const int interrupted = renewed.advance( 1750ms, 2000ms );
    CHECK( interrupted < rising );
    CHECK( interrupted > first + prone );
    CHECK( renewed.advance( 2200ms, 1550ms ) == first + prone );
    for( const auto length : { 200ms, 500ms, 1000ms, 3000ms, 8000ms } ) {
        track body{ 0ms, 0ms };
        CHECK( body.advance( 0ms, length ) == first );
        CHECK( body.advance( length / 3, length - length / 3 ) == first + prone );
        const int push = body.advance( length - 50ms, 50ms );
        CHECK( push > first + prone );
        CHECK( body.advance( length - 50ms, 50ms ) == push );
        CHECK( body.advance( length - 1ms, 1ms ) == realtime::monster_fall::last );
    }
}

TEST_CASE( "ordinary_zombie_fall_follows_authority_and_recovers_on_guest", "[zombie_fall]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    auto &zombie = spawn_test_monster( "mon_zombie", tripoint_bub_ms( 66, 65, 0 ) );
    host.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.step( 50ms, {} );
    const auto id = zombie.realtime_entity_id();
    REQUIRE( id != 0 );
    const efftype_id down( "downed" );
    peer_view client;
    creature_frame previous;
    zombie.add_effect( down, 2_turns );
    zombie.set_value( "modern_down_ms", 2000.0 );
    bool saw_fall = false, saw_hold = false, saw_rise = false;
    for( int tick = 1; tick <= 40; ++tick ) {
        sim.step( 50ms, {} );
        const auto frame = creature_frame::capture( host, tick );
        REQUIRE( client.apply_creatures( frame.encode( previous ) ) );
        REQUIRE( client.creatures.count( id ) );
        const auto &remote = client.creatures.at( id );
        const bool seen = std::find( remote.effects.begin(), remote.effects.end(), "downed" ) != remote.effects.end();
        CHECK( seen == zombie.has_effect( down ) );
        CHECK( seen == ( tick < 40 ) );
        const int local = seen ? monster_fall::pose( id ) : -1;
        CHECK( remote.fall_frame == local );
        if( tick == 15 || tick == 31 ) {
            peer_view late;
            REQUIRE( late.apply_creatures( frame.encode( {} ) ) );
            REQUIRE( late.creatures.count( id ) );
            CHECK( late.creatures.at( id ).fall_frame == local );
            CHECK( local >= monster_fall::first + monster_fall::prone );
        }
        saw_fall |= local > 16 && local < 26;
        saw_hold |= local == 26;
        saw_rise |= local > 26;
        previous = frame;
    }
    CHECK( saw_fall );
    CHECK( saw_hold );
    CHECK( saw_rise );
    CHECK( monster_fall::active.count( id ) == 0 );
    CHECK( client.creatures.at( id ).fall_frame == -1 );
    // Ordinary push knockdowns expire on the action-second boundary.
    // Keep the next native stand attempt outside this short test window.
    zombie.realtime_next_decision = zombie.realtime_next_status + 3s;
    zombie.add_effect( down, 1_turns );
    bool native_hold = false, native_rise = false;
    for( int tick = 41; tick <= 82; ++tick ) {
        sim.step( 50ms, {} );
        const auto frame = creature_frame::capture( host, tick );
        REQUIRE( client.apply_creatures( frame.encode( previous ) ) );
        REQUIRE( client.creatures.count( id ) );
        const int pose = client.creatures.at( id ).fall_frame;
        if( !zombie.has_effect( down ) ) {
            CHECK( pose == -1 );
            break;
        }
        CHECK( pose == monster_fall::pose( id ) );
        if( zombie.get_effect_dur( down ) > 0_turns ) {
            CHECK( pose <= 26 );
        }
        native_hold |= pose == 26;
        native_rise |= pose > 26;
        previous = frame;
    }
    CHECK( native_hold );
    CHECK( native_rise );
    CHECK_FALSE( zombie.has_effect( down ) );
    const auto head_y = []( int frame ) {
        return fp3d_zombie_fall::poses[frame - fp3d_zombie_fall::first].skull.y;
    };
    CHECK( head_y( 30 ) < head_y( 33 ) );
    CHECK( head_y( 38 ) < head_y( 30 ) );
    const auto &poses = fp3d_zombie_fall::poses;
    // A rigid sprite rotation cannot keep a hand planted through the
    // second push while the hip rises and the trailing boot slides in.
    CHECK( poses[5].knee.y > poses[1].knee.y );
    CHECK( poses[5].fore > poses[5].hind );
    CHECK( poses[6].palm.y == poses[8].palm.y );
    CHECK( poses[6].skull.y < poses[8].skull.y );
    CHECK( poses[19].palm.y == poses[22].palm.y );
    CHECK( poses[19].hip.y > poses[22].hip.y );
    CHECK( poses[19].boot.x < poses[22].boot.x );
    CHECK( poses[10].nod > poses[14].nod );
}

TEST_CASE( "hulk_smash_redraws_both_fists_and_plants_feet", "[hulk_attack][ultica_attack]" )
{
    namespace attack = realtime::monster_attack;
    namespace hulk = fp3d_hulk_attack;
    using namespace fp3d_creature_walk;
    const int first = ultica_species( "mon_zombie_hulk" );
    REQUIRE( first >= first_ultica );
    CHECK( fp3d_creature_attack::species_for( "UNDEAD_PEOPLE_BASE", "mon_zombie_hulk" ) == first );
    CHECK( fp3d_creature_attack::species_for( "UNDEAD_PEOPLE_BASE", "mon_zombie" ) == 0 );
    int count = 0;
    for( int v = first; v < first_ultica + int( std::size( ultica_poses ) ) &&
         movement_body( v ).id == "mon_zombie_hulk"; ++v ) {
        ++count;
        const auto &body = movement_body( v );
        const bool tall = body.height == 96;
        const auto lift = hulk::sample( tall, 14 );
        const auto smash = hulk::sample( tall, 20 );
        CHECK( smash.fist.y - lift.fist.y >= 50 );
        CHECK( smash.rear_fist.y - lift.rear_fist.y >= 50 );
        CHECK( smash.lean.y - lift.lean.y >= 10 );
        CHECK( smash.fist.x + 12 < smash.rear_fist.x );
        CHECK( hulk::sample( tall, 23 ).fist.y == smash.fist.y );
        CHECK( hulk::sample( tall, 26 ).fist.y < smash.fist.y );
        // Above the raised head only the arms are visible. Check that
        // both arms reuse skin texels rather than flat palette fills.
        int near_pixels = 0, far_pixels = 0;
        for( const auto &row : hulk::draw( body, 14 ) ) {
            if( !row.solid && row.y < ( tall ? 21 : body.top - 3 ) ) {
                ( row.x < ( tall ? 19 : 32 ) ? near_pixels : far_pixels ) += row.length;
            }
        }
        CHECK( near_pixels > 40 );
        CHECK( far_pixels > 40 );
        for( int frame = attack::first; frame <= attack::zombie_last; ++frame ) {
            const int tick = ( frame - attack::first ) % attack::span;
            CAPTURE( frame, v );
            const bool idle = tick < 3 || tick >= 48;
            if( !idle ) {
                // Each lower leg must keep every source row through the
                // deepest crouch. Testing only the sole misses split knees.
                const int knee = tall ? 64 : body.left == 4 ? 65 : 68;
                int next = knee;
                for( const auto &row : hulk::draw( body, frame - attack::first ) ) {
                    if( row.v == next && row.y == next && row.x == body.left &&
                        row.length == body.right - body.left && !row.solid ) {
                        ++next;
                    }
                }
                REQUIRE( next == body.bottom );
            }
            for( bool mirror : { false, true } ) {
                for( bool atlas : { false, true } ) {
                    int vertices = 0;
                    bool valid = true, planted = false;
                    movement_mesh( v, frame, mirror, atlas,
                    [&]( float u, float t, float x, float y ) {
                        ++vertices;
                        valid &= u >= 0 && u <= 1 && t >= 0 && t <= 1 && std::isfinite( x + y );
                        if( idle ) {
                            valid &= u == x && t == y;
                        }
                        if( !atlas ) {
                            // Consecutive strips must share the exact same edge,
                            // even where SDL truncates destination coordinates.
                            valid &= y == std::round( y * body.height ) / body.height;
                            if( t > .90f && std::abs( x - u ) < .0001f && std::abs( y - t ) < .0001f ) {
                                planted = true;
                            }
                        }
                    } );
                    CHECK( valid );
                    CHECK( ( atlas || planted ) );
                    // A single deformed grid cannot reproduce the painted runs.
                    CHECK( ( idle ? vertices == 4 : vertices > 256 ) );
                }
            }
        }
    }
    CHECK( count == 3 );
}

TEST_CASE( "ultica_melee_keeps_the_selected_foreground_and_feet", "[ultica_attack]" )
{
    namespace attack = realtime::monster_attack;
    using namespace fp3d_creature_walk;
    for( const auto pack : { "UltimateCataclysm", "Chibi_Ultica", "Alternative Ultica" } ) {
        CHECK( fp3d_creature_attack::supports( pack ) );
        CHECK_FALSE( fp3d_creature_attack::udp_zombie( pack, "mon_zombie", attack::impact, false, 35 ) );
    }
    CHECK( fp3d_creature_attack::supports( "UNDEAD_PEOPLE_BASE" ) );
    for( const auto pack : { "retrodays", "SmashButton_iso", "Ultica_iso", "MshockXottoplus", "custom", "" } ) {
        CHECK_FALSE( fp3d_creature_attack::supports( pack ) );
    }
    namespace pixels = fp3d_creature_attack;
    on_out_of_scope clear_masks( [] { pixels::reset(); } );
    CHECK( fp3d_creature_attack::udp_zombie( "UNDEAD_PEOPLE_BASE", "mon_zombie", attack::impact, false, 35 ) );
    int variant = first_ultica;
    for( const auto &rig : ultica_poses ) {
        const auto &body = rig.body;
        const int action = attack::classify( body.id, "", "" ) * attack::span;
        CAPTURE( body.id, variant );
        const int key = -2 - 2 * variant;
        pixels::thread_images().cells[key] = pixels::trace( body.width, body.height, variant, [&]( int x, int y ) {
            return x >= body.left && x < body.right && y >= body.top && y < body.bottom;
        } );
        for( const bool mirror : { false, true } ) {
            for( const bool atlas : { false, true } ) {
                for( const int phase : { attack::first, attack::first + 14, attack::impact, attack::last } ) {
                    int count = 0;
                    bool valid = true, moved = false;
                    float x0 = 0, y0 = 0, prev_x = 0, prev_y = 0;
                    movement_mesh( key, action + phase, mirror, atlas, [&]( float u, float v, float x, float y ) {
                        // Check the same two triangles as SDL. Lifting a long arm
                        // must not fold a cell back across the shoulder.
                        if( count % 4 == 0 ) {
                            x0 = x;
                            y0 = y;
                        } else if( count % 4 >= 2 ) {
                            valid &= ( prev_x - x0 ) * ( y - y0 ) - ( prev_y - y0 ) * ( x - x0 ) <= 1e-7f;
                        }
                        prev_x = x;
                        prev_y = y;
                        ++count;
                        valid &= std::isfinite( x ) && std::isfinite( y ) &&
                                 u >= 0 && u <= 1 && v >= 0 && v <= 1;
                        moved |= u != x || v != y;
                        if( v == 1 && body.id == "mon_zombie" ) {
                            valid &= u == x && v == y;
                        }
                    } );
                    const bool idle = phase == attack::first || phase == attack::last;
                    REQUIRE( valid );
                    REQUIRE( count > 0 );
                    CHECK( moved != idle );
                    if( idle ) {
                        CHECK( count == 4 );
                    }
                }
            }
        }
        ++variant;
    }
}

TEST_CASE( "udp_nonhuman_attack_poses_survive_deltas_and_late_join", "[zombie_attack]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    auto &dog = spawn_test_monster( "mon_dog", tripoint_bub_ms( 66, 65, 0 ) );
    auto &bear = spawn_test_monster( "mon_bear", tripoint_bub_ms( 65, 66, 0 ) );
    host.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.step( 50ms, {} );
    const auto a = dog.realtime_entity_id();
    const auto b = bear.realtime_entity_id();
    REQUIRE( a != 0 );
    REQUIRE( b != 0 );
    override_option hide_locally( "FP3D_CREATURE_ANIMATION", "false" );
    const int style = GENERATE( int( monster_attack::bite ), int( monster_attack::acid_spray ),
                                int( monster_attack::scream ), int( monster_attack::discharge ),
                                int( monster_attack::detonate ), int( monster_attack::shoot ),
                                int( monster_attack::cast_spell ), int( monster_attack::zombie_voice ) );
    creature_progress::actions[a] = { 0ms, 400ms, .7f, true, style };
    creature_progress::actions[b] = { 0ms, 400ms, .7f, true, monster_attack::rake };
    peer_view viewer;
    creature_frame previous;
    for( int tick = 1; tick <= 4; ++tick ) {
        if( tick == 2 ) {
            creature_progress::cooldown( a, 400ms, 1000ms, style );
            creature_progress::actions.erase( b );
        } else if( tick > 2 ) {
            creature_progress::begin_step( tick == 3 ? 700ms : 1000ms );
        }
        const auto frame = creature_frame::capture( host, tick );
        REQUIRE( viewer.apply_creatures( frame.encode( previous ) ) );
        peer_view joining;
        REQUIRE( joining.apply_creatures( frame.encode( {} ) ) );
        for( auto id : { a, b } ) {
            REQUIRE( viewer.creatures.count( id ) );
            REQUIRE( joining.creatures.count( id ) );
            CHECK( viewer.creatures.at( id ).attack_frame == monster_attack::pose( id ) );
            CHECK( joining.creatures.at( id ).attack_frame == monster_attack::pose( id ) );
        }
        if( tick == 1 ) {
            CHECK( viewer.creatures.at( a ).attack_frame != viewer.creatures.at( b ).attack_frame );
        } else {
            CHECK( viewer.creatures.at( b ).attack_frame == -1 );
            CHECK( ( viewer.creatures.at( a ).attack_frame >= 0 ) == ( tick < 4 ) );
        }
        previous = frame;
    }
}

TEST_CASE( "resolved_creature_skills_have_poses_in_every_supported_pack", "[special_cast][skill_catalog]" )
{
    namespace a = realtime::monster_attack;
    namespace p = fp3d_creature_attack;
    for( const char *pack : { "UNDEAD_PEOPLE_BASE", "UltimateCataclysm", "Alternative Ultica", "Chibi_Ultica" } ) {
        REQUIRE( p::supports( pack ) );
    }
    CHECK_FALSE( p::supports( "RetroDays" ) );
    int checked = 0;
    std::set<int> seen;
    for( const auto &type : MonsterGenerator::generator().get_all_mtypes() ) {
        for( const auto &entry : type.special_attacks ) {
            CAPTURE( type.id.str(), entry.first );
            const int action = realtime::attack_animation( type, entry.first );
            REQUIRE( action >= 0 );
            REQUIRE( action < a::count );
            ++checked;
            seen.insert( action );
        }
    }
    CHECK( checked > 1000 );
    for( int action : seen ) {
        CAPTURE( action );
        const int base = a::first + action * a::span;
        for( int tick : { 0, 20, 50 } ) {
            int marks = 0;
            p::cast_fx( p::glyph, base + tick, false, [&]( p::accent ) { ++marks; } );
            CHECK( ( marks > 0 ) == ( tick == 20 && action != a::zombie_voice ) );
            int corners = 0;
            p::mesh( p::glyph, base + tick, false, [&]( float u, float v, float x, float y ) {
                CHECK( u == x );
                CHECK( v == y );
                ++corners;
            } );
            CHECK( corners == 4 );
        }
    }
    CHECK( a::named_special( "RESURRECT" ) == a::revive );
    CHECK( a::named_special( "UPGRADE" ) == a::empower );
    CHECK( a::named_special( "SPLIT" ) == a::divide_body );
    CHECK( a::named_special( "GROWPLANTS" ) == a::roots );
    CHECK( a::named_special( "FUNGAL_TRAIL" ) == a::spore_burst );
    CHECK( a::named_special( "feral_weapon_heavy_flashlight" ) == a::smash );
    CHECK( a::spell_animation( "phase_shrike_teleport" ) == a::teleport );
    CHECK( a::gun_animation( "feral_human_thrown_rock", true ) == a::throw_arc );
    CHECK( a::gun_animation( "hk_mp5", false ) == a::shoot );
}

TEST_CASE( "zombie_calls_only_part_the_lips", "[special_cast][zombie_voice]" )
{
    namespace a = realtime::monster_attack;
    namespace p = fp3d_creature_attack;
    const auto &zombie = mtype_id( "mon_zombie" ).obj();
    CHECK( realtime::attack_animation( zombie, "PARROT" ) == a::zombie_voice );
    CHECK( realtime::attack_animation( zombie, "PARROT_AT_DANGER" ) == a::zombie_voice );
    for( const char *key : { "SHRIEK", "SHRIEK_ALERT", "SHRIEK_STUN" } ) {
        const auto &type = mtype_id( std::string( key ) == "SHRIEK" ? "mon_zombie_shrieker" :
                                    "mon_zombie_screecher" ).obj();
        const int style = realtime::attack_animation( type, key );
        REQUIRE( style == a::scream );
        int waves = 0;
        p::cast_fx( p::glyph, a::impact + style * a::span, false, [&]( p::accent ) { ++waves; } );
        CHECK( waves > 0 );
    }
    CHECK( realtime::attack_animation( mtype_id( "mon_dog" ).obj(), "PARROT" ) == a::mimic );
    CHECK( a::spell_animation( "create_noise" ) == a::mimic );

    p::reset();
    on_out_of_scope cleanup( [] { p::reset(); } );
    const int base = a::first + a::zombie_voice * a::span;
    for( int key : { -2, p::atlas_key( 5 ) } ) {
        const int scale = key == -2 ? 1 : 2;
        const int size = 32 * scale;
        auto &cell = p::thread_images().cells[key];
        cell = p::trace( size, size, 0, []( int, int ) { return true; } );
        cell.joints = p::find_joints( 0x18ba26f7u );
        REQUIRE( cell.joints );
        for( bool mirror : { false, true } ) {
            int opening = 0;
            for( int tick : { 0, 13, 20, 34, 50 } ) {
                CAPTURE( key, mirror, tick );
                int changes = 0;
                p::cast_fx( key, base + tick, mirror, []( p::accent ) {
                    FAIL( "A vocalization emitted a particle" );
                } );
                fp3d_creature_walk::movement_mesh( key, base + tick, mirror, key != -2,
                [&]( float u, float v, float x, float y ) {
                    if( u != x || v != y ) {
                        ++changes;
                        const float col = mirror ? 1 - x : x;
                        CHECK( col >= 14.f / 32 );
                        CHECK( col <= 19.f / 32 );
                        CHECK( y >= 11.f / 32 );
                        CHECK( y <= 14.f / 32 );
                    }
                } );
                CHECK( ( changes > 0 ) == ( tick != 0 && tick != 50 ) );
                if( tick == 13 ) {
                    opening = changes;
                } else if( tick == 20 ) {
                    CHECK( changes > opening );
                }
            }
        }
    }
}

TEST_CASE( "ambient_skill_animation_requires_an_actual_event", "[special_cast][skill_catalog]" )
{
    using namespace std::chrono_literals;
    namespace a = realtime::monster_attack;
    using realtime::creature_progress::decision;
    clear_map();
    clear_avatar();
    auto &source = spawn_test_monster( "mon_zombie_necro", tripoint_bub_ms( 68, 65, 0 ) );
    const std::string key = "RESURRECT";
    const auto &action = *source.type->special_attacks.at( key );
    decision observed( source );
    CHECK_FALSE( decision::invoke( source, key, action ) );
    CHECK_FALSE( observed.release_source() );
    a::flashes().clear();
    on_out_of_scope cleanup( [] { a::flashes().clear(); } );
    a::play_instant( 42, a::spore_burst, 100ms );
    CHECK( a::pose( 42 ) == a::first + a::spore_burst * a::span );
    a::advance_flashes( 400ms );
    a::play_instant( 42, a::spore_burst, 400ms );
    CHECK( a::pose( 42 ) == a::impact + a::spore_burst * a::span );
    a::advance_flashes( 850ms );
    CHECK( a::pose( 42 ) == -1 );
}

TEST_CASE( "instant_and_removed_creatures_reach_each_realtime_viewer", "[special_cast][skill_catalog]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    namespace a = realtime::monster_attack;
    namespace fx = fp3d_spell_fx;
    const int mode = GENERATE( 0, 1, 2 );
    const int style = GENERATE( int( a::spore_burst ), int( a::disappear ), int( a::dynamo ) );
    const char *kind = style == a::spore_burst ? "mon_fungaloid" :
                       style == a::disappear ? "mon_spore" : "mon_generator";
    CAPTURE( mode, kind );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87402 ) );
    guest.name = "Witness";
    host.setpos( here, tripoint_bub_ms( mode == 2 ? 61 : 65, 65, 0 ) );
    guest.setpos( here, tripoint_bub_ms( mode == 2 ? 65 : 61, 65, 0 ) );
    auto &source = spawn_test_monster( kind, tripoint_bub_ms( 69, 65, 0 ) );
    const auto spot = source.pos_abs();
    source.set_special( source.type->special_attacks.begin()->first, 0 );
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    const override_option playback( "FP3D_CREATURE_ANIMATION", mode == 2 ? "false" : "true" );
    const override_option pack( "TILES", "Chibi_Ultica" );
    const override_option no_spells( "FP3D_SPELL_EFFECTS", "false" );
    fx::reset();
    on_out_of_scope cleanup( [&] {
        fx::reset();
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    peer_view client;
    auto previous = creature_frame::capture( guest, 1 );
    if( mode ) {
        REQUIRE( client.apply_creatures( previous.encode( {} ) ) );
    }
    for( int tick = 2; tick < 100; ++tick ) {
        sim.step( 25ms, {} );
        if( mode ) {
            auto update = creature_frame::capture( guest, tick );
            const auto wire = update.encode( previous );
            const override_option receiving( "FP3D_CREATURE_ANIMATION", "true" );
            REQUIRE( client.apply_creatures( wire ) );
            previous = update;
        }
        if( style == a::disappear ) {
            const auto &events = mode ? client.spell_effects : fx::local;
            if( events.empty() ) {
                continue;
            }
            REQUIRE( events.size() == 1 );
            CHECK( events.front().shape == fx::form::departure );
            CHECK( events.front().to == spot );
            CHECK( fx::local.empty() == ( mode == 2 ) );
            CHECK( previous.encode( {} ).find( "spell_fx" ) == std::string::npos );
            return;
        }
        const auto id = source.realtime_entity_id();
        const int frame = a::pose( id );
        if( frame < a::impact + style * a::span ) {
            continue;
        }
        REQUIRE( frame <= a::last + style * a::span );
        if( mode ) {
            REQUIRE( client.creatures.count( id ) );
            CHECK( client.creatures.at( id ).attack_frame == frame );
        }
        return;
    }
    FAIL( "Expected instant ability or departure" );
}

TEST_CASE( "turret_recoil_leaves_the_post_and_tripod_fixed", "[zombie_attack][special_cast]" )
{
    namespace a = realtime::monster_attack;
    namespace p = fp3d_creature_attack;
    for( uint32_t key : { 0x6e25353bu, 0x4c134d57u, 0xab1e5f6cu, 0xc641ebd9u } ) {
        const auto *joints = p::find_joints( key );
        const auto *port = p::find_port( joints, a::shoot );
        REQUIRE( port );
        REQUIRE( port->mount );
        for( int scale : { 1, 2 } ) {
            const int height = 25 * scale;
            const int support = 3 + ( height * port->mount + 127 ) / 255;
            auto sprite = p::trace( 64, 64, 0, [&]( int x, int y ) {
                return y >= 3 && y < 3 + height && x >= 6 && x < 6 + height &&
                       ( y < support || y >= height || x == 6 + height / 2 );
            } );
            sprite.joints = joints;
            for( int tick = 0; tick < a::span; ++tick ) {
                CAPTURE( key, tick, scale );
                const auto strips = p::draw( sprite, a::first + a::shoot * a::span + tick );
                REQUIRE_FALSE( strips.empty() );
                const int dx = strips.front().x - strips.front().u;
                if( tick == a::impact - a::first ) {
                    CHECK( ( port->x < 100 ? dx : -dx ) > 0 );
                } else if( tick < a::impact - a::first || tick == a::span - 1 ) {
                    CHECK( dx == 0 );
                }
                CHECK( std::all_of( strips.begin(), strips.end(), [&]( const p::run &r ) {
                    return r.v == r.y && r.x == r.u + ( r.v < support ? dx : 0 );
                } ) );
            }
        }
    }
}

TEST_CASE( "special_casts_use_the_selected_silhouette_and_expire", "[zombie_attack][special_cast]" )
{
    using namespace std::chrono_literals;
    namespace a = realtime::monster_attack;
    namespace p = fp3d_creature_attack;
    CHECK( a::classify( "", "", "SHRIEK_STUN" ) == a::scream );
    CHECK( a::classify( "", "", "ACID_BARF" ) == a::acid_spray );
    CHECK( a::classify( "", "", "TAZER" ) == a::discharge );
    CHECK( a::classify( "", "", "shock_cone" ) == a::discharge );
    CHECK( a::classify( "", "", "SUICIDE" ) == a::detonate );
    CHECK( a::classify( "", "", "KAMIKAZE" ) == a::detonate );
    p::reset();
    on_out_of_scope cleanup( [] {
        p::reset();
        a::flashes().clear();
    } );
    const int key = p::atlas_key( 2 );
    p::thread_images().cells[key] = p::trace( 64, 64, 0, []( int x, int y ) {
        return x >= 16 && x < 56 && y >= 12 && y < 58;
    } );
    for( int style = a::acid_spray; style < a::count; ++style ) {
        CAPTURE( style );
        for( int tick : { 0, 14, 20, 50 } ) {
            const int frame = a::first + style * a::span + tick;
            std::vector<p::accent> direct, mirrored;
            p::cast_fx( key, frame, false, [&]( p::accent c ) { direct.push_back( c ); } );
            p::cast_fx( key, frame, true, [&]( p::accent c ) { mirrored.push_back( c ); } );
            REQUIRE( direct.size() == mirrored.size() );
            CHECK( direct.empty() == ( style == a::zombie_voice || tick == 0 || tick == 50 ||
                                       ( tick == 14 && style == a::shoot ) ) );
            for( size_t i = 0; i < direct.size(); ++i ) {
                CHECK( direct[i].l < direct[i].r );
                CHECK( direct[i].t < direct[i].b );
                CHECK( direct[i].l == 1.f - mirrored[i].r );
                CHECK( direct[i].rgb == mirrored[i].rgb );
            }
        }
    }
    a::flashes()[77] = { 100ms, a::cast_spell, a::impact };
    a::advance_flashes( 250ms );
    CHECK( a::pose( 77 ) == a::cast_spell * a::span + a::impact + 10 );
    a::advance_flashes( 550ms );
    CHECK( a::flashes().empty() );
}

TEST_CASE( "udp_melee_styles_follow_the_action_and_recover", "[zombie_attack]" )
{
    namespace attack = realtime::monster_attack;
    using namespace std::chrono_literals;
    CHECK( attack::classify( "mon_zombie", "human", "bite_humanoid" ) == attack::bite );
    CHECK( attack::classify( "mon_zombie", "human", "grab" ) == attack::grab );
    CHECK( attack::classify( "mon_zombie", "human", "scratch_humanoid" ) == attack::rake );
    CHECK( attack::classify( "mon_dog", "dog", "" ) == attack::bite );
    CHECK( attack::classify( "mon_deer", "horse", "mutant_antler" ) == attack::ram );
    CHECK( attack::classify( "mon_ant", "insect", "" ) == attack::clamp );
    CHECK( attack::classify( "mon_blob", "blob", "" ) == attack::surge );
    CHECK( attack::classify( "mon_zombie_spitter", "human", "ACID" ) == attack::acid_spray );
    namespace progress = realtime::creature_progress;
    on_out_of_scope clear( [] { progress::actions.clear(); } );
    progress::cooldown( 1, 0ms, 100ms );
    CHECK( attack::pose( 1 ) == -1 );
    namespace pixels = fp3d_creature_attack;
    pixels::reset();
    on_out_of_scope clear_masks( [] { pixels::reset(); } );
    pixels::thread_images().cells[-2] = pixels::trace( 32, 32, 0, []( int x, int y ) {
        return x > 2 && x < 29 && y >= 6;
    } );
    for( int style = 0; style < attack::count; ++style ) {
        const int base = style * attack::span;
        progress::cooldown( 1, 0ms, 1000ms, style );
        CHECK( attack::pose( 1 ) == base + attack::impact );
        progress::begin_step( 999ms );
        CHECK( attack::pose( 1 ) == base + attack::last );
        progress::begin_step( 1000ms );
        CHECK( attack::pose( 1 ) == -1 );
        for( const bool mirror : { false, true } ) {
            for( const int phase : { attack::first, attack::impact, attack::last } ) {
                bool moved = false;
                int vertices = 0;
                fp3d_creature_walk::movement_mesh( -2,
                base + phase, mirror, false, [&]( float u, float v, float x, float y ) {
                    moved |= u != x || v != y;
                    ++vertices;
                } );
                REQUIRE( vertices > 0 );
                if( style == attack::searchlight ) {
                    // The emitter is fixed. Its beam must sweep in both orientations.
                    CHECK_FALSE( moved );
                    const auto beam_rows = [&]( int frame ) {
                        std::set<float> rows;
                        pixels::cast_fx( -2, base + frame, mirror, [&]( pixels::accent light ) {
                            rows.insert( light.t );
                        } );
                        return rows;
                    };
                    const auto rows = beam_rows( phase );
                    if( phase == attack::impact ) {
                        REQUIRE_FALSE( rows.empty() );
                        const auto earlier = beam_rows( attack::first + 10 );
                        REQUIRE_FALSE( earlier.empty() );
                        CHECK( earlier != rows );
                    } else {
                        CHECK( rows.empty() );
                    }
                } else {
                    // A featureless test rectangle has no mouth to move.
                    CHECK( moved == ( phase == attack::impact && style != attack::zombie_voice ) );
                }
            }
        }
    }
}

TEST_CASE( "melee_landmarks_follow_foregrounds_at_both_resolutions", "[pixel_attack][ultica_attack]" )
{
    namespace pixels = fp3d_creature_attack;
    namespace attack = realtime::monster_attack;
    using form = pixels::anatomy;
    uint32_t previous = 0;
    REQUIRE( std::size( pixels::attack_joints ) >= 3073 );
    for( const auto &skin : pixels::attack_joints ) {
        CAPTURE( skin.signature );
        REQUIRE( skin.signature > previous );
        REQUIRE( pixels::find_joints( skin.signature ) == &skin );
        previous = skin.signature;
        const auto type = skin.form;
        const bool hands = type == form::arm || type == form::pair || type == form::grip ||
                           type == form::low || type == form::raised;
        const bool teeth = type == form::jaw || type == form::fang;
        const int style = hands ? attack::smash : teeth ? attack::bite :
                          type == form::pincer ? attack::clamp : type == form::beak ? attack::peck :
                          type == form::paw ? attack::rake : type == form::horn ? attack::ram :
                          type == form::sting ? attack::sting : type == form::vine ? attack::lash :
                          type == form::wing ? attack::dive : type == form::core ? attack::surge :
                          type == form::tool ? attack::mechanical : type == form::kick ? attack::kick :
                          attack::lunge;
        for( int size : { 32, 64 } ) {
            const pixels::strike wind( skin, size, size, style, 1.f, 0.f, 0.f );
            const pixels::strike hit( skin, size, size, style, 0.f, 1.f, 1.f );
            const auto travel = [&]( float u, float v ) {
                const auto a = wind.at( skin.left ? 1 - u : u, v );
                const auto b = hit.at( skin.left ? 1 - u : u, v );
                return std::abs( std::round( a.x ) - std::round( b.x ) ) +
                       std::abs( std::round( a.y ) - std::round( b.y ) );
            };
            CHECK( travel( hit.tx, hit.ty ) >= 1.f );
            if( hands || type == form::paw || type == form::pincer || type == form::fang ) {
                CHECK( travel( hit.sx, hit.sy ) >= 1.f );
            }
            if( hands || teeth || type == form::horn || type == form::beak ) {
                CHECK( travel( .5f, .99f ) == 0.f );
            }
        }
    }
}

TEST_CASE( "creature_pixel_attacks_keep_both_supporting_legs", "[pixel_attack][ultica_attack]" )
{
    namespace attack = realtime::monster_attack;
    namespace pixels = fp3d_creature_attack;
    for( const int size : { 10, 16, 20, 24, 32, 48, 64, 96, 128 } ) {
        for( int x = 0; x <= size; ++x ) {
            const float mirrored = 1.f - static_cast<float>( x ) / size;
            REQUIRE( pixels::pixel_offset( mirrored, size, size ) == size - x );
            for( int atlas : { size, 1536, 4096 } ) {
                const int origin = atlas / size > 1 ? size : 0;
                const float u = pixels::texel_edge( 1.f - mirrored, origin, size, atlas );
                REQUIRE( static_cast<int>( u * atlas ) == origin + x );
            }
        }
        const int left = size / 3, right = 2 * size / 3;
        const int hip = size * 3 / 5;
        const auto shape = pixels::trace( size, size, 0, [&]( int x, int y ) {
            return y >= hip ? x == left || x == right :
                   ( x >= left && x <= right ) || ( x > right && y == size / 3 );
        } );
        for( const auto style : { attack::smash, attack::grab, attack::bite, attack::ram,
                                  attack::peck, attack::mechanical, attack::thrust } ) {
            for( int tick = 1; tick < 48; ++tick ) {
                CAPTURE( size, style, tick );
                std::vector<unsigned char> painted( size * size );
                for( const auto &row : pixels::draw( shape, attack::first + style * attack::span + tick ) ) {
                    for( int i = 0; i < row.length; ++i ) {
                        const int x = row.x + i;
                        if( x >= 0 && x < size && row.y >= 0 && row.y < size ) {
                            painted[row.y * size + x] = 1;
                        }
                    }
                }
                bool intact = true;
                for( int y = hip; y < size; ++y ) {
                    intact &= painted[y * size + left] && painted[y * size + right];
                }
                REQUIRE( intact );
            }
        }
    }
}

TEST_CASE( "chibi_zombie_fingers_follow_the_whole_forearm", "[pixel_attack][ultica_attack]" )
{
    namespace pixels = fp3d_creature_attack;
    namespace attack = realtime::monster_attack;
    using namespace fp3d_creature_walk;
    int count = 0;
    for( const auto &skin : ultica_poses ) {
        const auto &body = skin.body;
        if( body.id != "mon_zombie" || body.width != 32 || body.height != 32 ) {
            continue;
        }
        ++count;
        const int rig = first_ultica + ( &skin - ultica_poses );
        for( int scale : { 1, 2 } ) {
            CAPTURE( rig, scale );
            const auto shape = pixels::trace( 32 * scale, 32 * scale, rig, [&]( int x, int y ) {
                x /= scale;
                y /= scale;
                return ( x >= body.left && x < 18 && y >= body.top ) ||
                       ( x >= 18 && x < body.right && y >= 14 && y <= 20 );
            } );
            for( int phase : { attack::first + 14, attack::impact } ) {
                const auto rows = pixels::draw( shape, phase );
                const auto displacement = [&]( int x, int y ) {
                    for( const auto &run : rows ) {
                        if( run.v == y * scale && run.u <= x * scale && run.u + run.length > x * scale ) {
                            return run.y - run.v;
                        }
                    }
                    return -1000;
                };
                const int palm = displacement( 26, 16 );
                const int finger = displacement( 26, 20 );
                CHECK( palm == finger );
                CHECK( finger == ( phase == attack::impact ? 4 : -8 ) * scale );
                CHECK( displacement( 10, 30 ) == 0 );
            }
        }
    }
    CHECK( count == 12 );
}

TEST_CASE( "attack_keeps_corner_connected_limbs_on_the_selected_atlas_slot", "[pixel_attack][ultica_attack]" )
{
    namespace attack = realtime::monster_attack;
    namespace pixels = fp3d_creature_attack;
    on_out_of_scope clear_masks( [] { pixels::reset(); } );
    const int key = pixels::atlas_key( 42 );
    const auto sample = [&]( int frame ) {
        std::vector<point> points;
        int n = 0;
        point begin;
        fp3d_creature_walk::movement_mesh( key, frame, false, true,
        [&]( float, float, float x, float y ) {
            const point p( std::lround( x * 16 ), std::lround( y * 16 ) );
            if( n % 4 == 0 ) {
                begin = p;
            } else if( n % 4 == 1 ) {
                for( int i = begin.x; i < p.x; ++i ) {
                    points.emplace_back( i, p.y );
                }
            }
            ++n;
        } );
        return points;
    };
    pixels::thread_images().cells[key] = pixels::trace( 16, 16, 0, []( int x, int y ) {
        return x == y;
    } );
    for( int style = 0; style < attack::count; ++style ) {
        for( int tick = 1; tick < 48; ++tick ) {
            CAPTURE( style, tick );
            auto points = sample( attack::first + style * attack::span + tick );
            REQUIRE_FALSE( points.empty() );
            size_t connected = 1;
            for( size_t i = 0; i < connected; ++i ) {
                for( size_t j = connected; j < points.size(); ++j ) {
                    if( std::abs( points[i].x - points[j].x ) <= 1 &&
                        std::abs( points[i].y - points[j].y ) <= 1 ) {
                        std::swap( points[connected++], points[j] );
                    }
                }
            }
            REQUIRE( connected == points.size() );
        }
    }
    const auto before = sample( attack::impact );
    pixels::forget_slot( 42 );
    pixels::thread_images().cells[key] = pixels::trace( 16, 16, 0, []( int x, int ) {
        return x == 8;
    } );
    CHECK( sample( attack::impact ) != before );
}

TEST_CASE( "udp_short_sleeve_knuckle_outline_stays_on_the_fist", "[zombie_attack]" )
{
    namespace attack = realtime::monster_attack;
    for( int frame = attack::first; frame <= attack::zombie_last; ++frame ) {
        for( bool mirror : { false, true } ) {
            // The top edge of the far fist occupies x=23..27 on row 12.
            // A head patch also sampling that row leaves a floating line.
            int corners = 0;
            int left = 0;
            int bottom = 0;
            int outlines = 0;
            fp3d_zombie_attack::mesh( 15, frame, mirror, [&]( float u, float v, float, float ) {
                const int x = std::lround( u * 32 );
                const int y = std::lround( v * 32 );
                if( corners % 4 == 0 ) {
                    left = x;
                    bottom = y;
                } else if( corners % 4 == 2 && left <= ( mirror ? 4 : 23 ) &&
                           x >= ( mirror ? 9 : 28 ) && y <= 12 && bottom > 12 ) {
                    ++outlines;
                    CHECK( bottom > 13 );
                }
                ++corners;
            } );
            CHECK( outlines == 1 );
        }
    }
}

TEST_CASE( "udp_zombie_attack_returns_to_the_selected_static_tile", "[zombie_attack]" )
{
    using namespace realtime::monster_attack;
    for( int variant = 1; variant <= 35; ++variant ) {
        for( bool mirror : { false, true } ) {
            for( bool atlas : { false, true } ) {
                for( int frame = first; frame <= zombie_last; ++frame ) {
                    const int phase = first + ( frame - first ) % span;
                    int count = 0;
                    bool moved = false;
                    bool valid = true;
                    fp3d_creature_walk::movement_mesh( variant, frame, mirror, atlas,
                    [&]( float u, float v, float x, float y ) {
                        ++count;
                        valid &= u >= 0 && u <= 1 && v >= 0 && v <= 1;
                        moved |= u != x || v != y;
                        if( v == 1 ) {
                            valid &= x == u && y == v;
                        }
                    } );
                    REQUIRE( valid );
                    REQUIRE( count > 0 );
                    if( phase == first || phase == realtime::monster_attack::last ) {
                        CHECK( count == 4 );
                        CHECK_FALSE( moved );
                    } else if( phase == impact || phase == first + 14 ) {
                        CHECK( moved );
                    }
                }
            }
        }
    }
}

TEST_CASE( "monster_obstacle_hit_matches_the_pose_and_visible_effects", "[monster_bash]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    const int mode = GENERATE( 0, 1, 2 ); // solo, host pursued, guest pursued
    const int scenario = GENERATE( 0, 1, 2, 3, 4 ); // shake, glass, rack, replacement, stun
    CAPTURE( mode, scenario );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87353 ) );
    guest.name = "Observer";
    const override_option animate( "FP3D_CREATURE_ANIMATION", mode == 2 ? "false" : "true" );
    const override_option debris( "FP3D_2D_DEBRIS", "true" );
    const override_option shake( "FP3D_2D_DOOR_SHAKE", "true" );
    const int dir = mode == 2 ? -1 : 1;
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto at = [&]( int dx ) {
        return start + tripoint_rel_ms( dir * dx, 0, 0 );
    };
    for( int i = -1; i <= 5; ++i ) {
        here.ter_set( at( i ), ter_str_id( "t_floor" ) );
        here.ter_set( at( i ) + tripoint::north, ter_str_id( "t_rock" ) );
        here.ter_set( at( i ) + tripoint::south, ter_str_id( "t_rock" ) );
    }
    host.setpos( here, at( mode == 2 ? 4 : 3 ) );
    guest.setpos( here, at( mode == 2 ? 3 : 4 ) );
    const auto site = at( 1 );
    const bool rack = scenario == 2;
    const bool heavy = scenario == 1 || rack;
    const std::string tile = rack ? "f_rack" : heavy ? "t_wall_glass" : "t_door_glass_c";
    if( rack ) {
        here.furn_set( site, furn_str_id( tile ) );
    } else {
        here.ter_set( site, ter_str_id( tile ) );
    }
    const auto intact = [&]() {
        return ( rack ? here.furn( site ).id().str() : here.ter( site ).id().str() ) == tile;
    };
    auto &attacker = spawn_test_monster( heavy ? "mon_zombie_hulk" : "mon_zombie", start );
    for( const auto &entry : attacker.type->special_attacks ) {
        attacker.disable_special( entry.first );
    }
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    fp3d_debris::reset();
    peer_view client;
    creature_frame previous;
    int windup_tick = 0;
    for( int tick = 1; tick <= 45; ++tick ) {
        sim.step( 50ms, {} );
        const auto id = attacker.realtime_entity_id();
        const auto pose = monster_attack::pose( id );
        const bool winding = creature_progress::winding_up( id );
        CAPTURE( tick, pose, windup_tick, attacker.bash_skill() );
        if( mode ) {
            const bool pending = fp3d_debris::pending_after( guest.getID().get_value(), guest.posz(),
                                 previous.last_impact );
            const auto frame = creature_frame::capture( guest, tick, &previous );
            CHECK( pending == !frame.debris.empty() );
            CHECK_FALSE( fp3d_debris::pending_after( guest.getID().get_value(), guest.posz(), frame.last_impact ) );
            const override_option remote( "FP3D_CREATURE_ANIMATION", "true" );
            REQUIRE( client.apply_creatures( frame.encode( previous ) ) );
            REQUIRE( client.creatures.count( id ) );
            const auto &body = client.creatures.at( id );
            CHECK( body.attack_frame == pose );
            CHECK( body.melee_windup == winding );
            previous = frame;
        }
        if( winding || !windup_tick ) {
            if( scenario != 3 || !windup_tick || tick <= windup_tick + 2 ) {
                REQUIRE( intact() );
            }
            REQUIRE( fp3d_debris::local.empty() );
            REQUIRE( client.debris.empty() );
            if( winding ) {
                CHECK( attacker.facing == ( dir < 0 ? FacingDirection::LEFT : FacingDirection::RIGHT ) );
                CHECK( pose >= monster_attack::first );
                CHECK( pose < monster_attack::impact );
                if( !windup_tick ) {
                    windup_tick = tick;
                    CHECK( pose == monster_attack::first );
                    if( scenario == 4 ) {
                        attacker.add_effect( efftype_id( "stunned" ), 10_turns );
                    }
                }
                if( scenario == 3 && tick == windup_tick + 2 ) {
                    here.ter_set( site, ter_str_id( "t_window" ) );
                }
            }
            continue;
        }
        if( scenario == 4 ) {
            CHECK( pose == -1 );
            CHECK( intact() );
            CHECK( fp3d_debris::local.empty() );
            return;
        }
        REQUIRE( pose == monster_attack::impact );
        if( scenario == 3 ) {
            CHECK( here.ter( site ) == ter_str_id( "t_window" ).id() );
            CHECK( fp3d_debris::local.empty() );
            CHECK( client.debris.empty() );
            return;
        }
        CHECK( intact() == !heavy );
        REQUIRE( fp3d_debris::local.size() == 1 );
        CHECK( fp3d_debris::local.front().shake == !heavy );
        CHECK( fp3d_debris::local.front().tile == tile );
        if( mode ) {
            REQUIRE( client.debris.size() == 1 );
            CHECK( client.debris.front().pos == here.get_abs( site ) );
            CHECK( client.debris.front().shake == !heavy );
            CHECK( client.debris.front().tile == tile );
        }
        sim.step( 50ms, {} );
        CHECK( monster_attack::pose( id ) > monster_attack::impact );
        return;
    }
    FAIL( "Expected a native obstacle strike" );
}

TEST_CASE( "monster_attacks_telegraph_before_resolving_for_each_player", "[creature_bar]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    const int mode = GENERATE( 0, 1, 2 );
    const std::string skill = GENERATE( "", "grab", "scratch_humanoid", "ACID" );
    const int outcome = GENERATE( 0, 1, 2 ); // stay, retreat, stun
    CAPTURE( mode, skill, outcome );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.name = "Observer";
    host.setpos( here, tripoint_bub_ms( mode == 2 ? 61 : 65, 65, 0 ) );
    guest.setpos( here, tripoint_bub_ms( mode == 2 ? 65 : 61, 65, 0 ) );
    avatar &victim = mode == 2 ? guest : host;
    if( skill == "grab" && outcome == 0 ) {
        // Suppress random dodges so we can check the actual hold and its recipient.
        victim.add_effect( efftype_id( "winded" ), 10_turns );
    }
    const bool ranged = skill == "ACID";
    auto &zombie = spawn_test_monster( ranged ? "mon_zombie_spitter" : "mon_zombie",
                                      tripoint_bub_ms( ranged ? 69 : 66, 65, 0 ) );
    for( const auto &entry : zombie.type->special_attacks ) {
        if( entry.first != skill ) {
            zombie.disable_special( entry.first );
        }
    }
    if( !skill.empty() ) {
        REQUIRE( zombie.has_special( skill ) );
        zombie.set_special( skill, 0 );
    }
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    peer_view client;
    creature_frame previous;
    bool started = false;
    const efftype_id attempted( "hit_by_player" );
    for( int tick = 1; tick <= 100; ++tick ) {
        player_command cmd;
        cmd.sequence = tick;
        cmd.movement.x = started && outcome == 1 ? -1 : 0;
        sim.step( 50ms, { { player_id{ mode == 2 ? 2u : 1u }, cmd } } );
        const auto id = zombie.realtime_entity_id();
        const bool winding = creature_progress::winding_up( id );
        const int pose = monster_attack::pose( id );
        const int style = ranged ? monster_attack::acid_spray : skill == "grab" ? monster_attack::grab :
                          skill == "scratch_humanoid" ? monster_attack::rake : monster_attack::smash;
        const int base = style * monster_attack::span;
        if( winding ) {
            CHECK( pose >= base + monster_attack::first );
            CHECK( pose < base + monster_attack::impact );
        } else if( started ) {
            CHECK( pose == ( outcome == 2 || ( ranged && outcome == 1 ) ? -1 : base + monster_attack::impact ) );
        }
        if( !started && !winding ) {
            continue;
        }
        if( mode ) {
            const auto frame = creature_frame::capture( guest, tick );
            REQUIRE( client.apply_creatures( frame.encode( previous ) ) );
            REQUIRE( client.creatures.count( id ) );
            CHECK( client.creatures.at( id ).melee_windup == winding );
            CHECK( client.creatures.at( id ).attack_frame == pose );
            const auto &remote = client.creatures.at( id );
            REQUIRE( remote.action_progress.has_value() == creature_progress::get( id ).has_value() );
            if( remote.action_progress ) {
                CHECK( std::abs( *remote.action_progress - *creature_progress::get( id ) ) <= .0051f );
            }
            CHECK( fp3d_attack_bar::warning( 64, remote.action_progress,
                                             remote.melee_windup ).has_value() == winding );
            previous = frame;
        }
        CHECK( fp3d_attack_bar::warning( 64, creature_progress::get( id ),
                                         winding ).has_value() == winding );
        if( winding ) {
            REQUIRE( creature_progress::get( id ) );
            if( !skill.empty() ) {
                CHECK( zombie.special_available( skill ) );
                CHECK_FALSE( victim.has_effect( efftype_id( "grabbed" ) ) );
            }
            if( !started && outcome == 2 ) {
                zombie.add_effect( efftype_id( "stunned" ), 3_turns );
            }
            started = true;
            CHECK_FALSE( zombie.has_effect( attempted ) );
        } else {
            CHECK( creature_progress::get( id ).has_value() == ( outcome != 2 ) );
            if( skill.empty() ) {
                CHECK( zombie.has_effect( attempted ) == ( outcome == 0 ) );
            } else {
                // Even a dodged attempt spends the skill cooldown, an interrupted one does not.
                CHECK( zombie.special_available( skill ) == ( outcome != 0 ) );
                if( skill == "grab" ) {
                    CHECK( victim.has_effect( efftype_id( "grabbed" ) ) == ( outcome == 0 ) );
                    CHECK_FALSE( ( mode == 2 ? host : guest ).has_effect( efftype_id( "grabbed" ) ) );
                }
            }
            return;
        }
    }
    FAIL( "Expected windup followed by recovery" );
}

TEST_CASE( "monster_specials_start_from_native_actions_and_reach_each_viewer",
           "[zombie_attack][special_cast]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    namespace a = realtime::monster_attack;
    namespace fx = fp3d_spell_fx;
    const int mode = GENERATE( 0, 1, 2 );
    const int style = GENERATE( int( a::acid_spray ), int( a::scream ), int( a::discharge ),
                                int( a::detonate ), int( a::shoot ), int( a::cast_spell ) );
    const char *kind = style == a::acid_spray ? "mon_zombie_spitter" : style == a::scream ?
                       "mon_zombie_shrieker" : style == a::discharge ? "mon_skitterbot" :
                       style == a::detonate ? "mon_zombie_gasbag" :
                       style == a::shoot ? "mon_turret" : "mon_flaming_eye";
    CAPTURE( mode, kind );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87401 ) );
    guest.name = "Observer";
    host.setpos( here, tripoint_bub_ms( mode == 2 ? 61 : 65, 65, 0 ) );
    guest.setpos( here, tripoint_bub_ms( mode == 2 ? 65 : 61, 65, 0 ) );
    const int range = style == a::discharge || style == a::detonate ? 1 : 3;
    auto &source = spawn_test_monster( kind, tripoint_bub_ms( 65 + range, 65, 0 ) );
    const auto spot = source.pos_abs();
    if( style == a::shoot ) {
        source.ammo = source.type->starting_ammo;
        REQUIRE_FALSE( source.ammo.empty() );
    }
    for( const auto &entry : source.type->special_attacks ) {
        if( ( style == a::scream && entry.first != "SHRIEK" ) ||
            ( style == a::detonate && entry.first != "SUICIDE" ) ||
            ( style == a::acid_spray && entry.first != "ACID" ) ) {
            source.disable_special( entry.first );
        } else {
            source.set_special( entry.first, 0 );
        }
    }
    host.recalc_sight_limits();
    guest.recalc_sight_limits();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    fx::reset();
    on_out_of_scope cleanup( [&] {
        fx::reset();
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    override_option no_spells( "FP3D_SPELL_EFFECTS", "false" );
    override_option pack( "TILES", "UltimateCataclysm" );
    override_option playback( "FP3D_CREATURE_ANIMATION", mode == 2 ? "false" : "true" );
    peer_view client;
    creature_frame previous;
    std::uint64_t id = 0;
    bool started = false;
    for( int tick = 1; tick <= 300; ++tick ) {
        sim.step( 25ms, {} );
        if( !id ) {
            id = source.realtime_entity_id();
        }
        const int frame = a::pose( id );
        const bool winding = creature_progress::winding_up( id );
        if( !started && !winding ) {
            continue;
        }
        if( mode ) {
            const auto update = creature_frame::capture( guest, tick );
            const auto wire = update.encode( previous );
            const override_option guest_playback( "FP3D_CREATURE_ANIMATION", "true" );
            REQUIRE( client.apply_creatures( wire ) );
            if( winding || style != a::detonate ) {
                REQUIRE( client.creatures.count( id ) );
                CHECK( client.creatures.at( id ).attack_frame == frame );
            } else {
                CHECK( fx::local.empty() == ( mode == 2 ) );
                REQUIRE( client.spell_effects.size() == 1 );
                CHECK( client.spell_effects.front().shape == fx::form::detonation );
                CHECK( client.spell_effects.front().to == spot );
                CHECK_FALSE( client.apply_creatures( wire ) );
                CHECK( update.encode( {} ).find( "spell_fx" ) == std::string::npos );
            }
            previous = update;
        }
        if( winding ) {
            REQUIRE( frame >= a::first + style * a::span );
            REQUIRE( frame < a::impact + style * a::span );
            started = true;
        } else {
            if( style != a::detonate ) {
                CHECK( frame == a::impact + style * a::span );
                if( style == a::shoot ) {
                    const auto &supply = *source.type->starting_ammo.begin();
                    CHECK( source.ammo.at( supply.first ) < supply.second );
                }
            } else if( !mode ) {
                REQUIRE( fx::local.size() == 1 );
                CHECK( fx::local.front().to == spot );
                std::vector<SDL_Vertex> mesh;
                fx::paint( mesh, fx::local.front(), 80.f, {}, {}, 32.f );
                CHECK_FALSE( mesh.empty() );
                mesh.clear();
                fx::paint( mesh, fx::local.front(), 800.f, {}, {}, 32.f );
                CHECK( mesh.empty() );
            }
            return;
        }
    }
    FAIL( "Expected native special windup and release" );
}

TEST_CASE( "creature_action_bar_tracks_elapsed_cost_and_blue_pixels", "[creature_bar]" )
{
    using namespace std::chrono_literals;
    namespace progress = realtime::creature_progress;
    on_out_of_scope clear( [] { progress::actions.clear(); } );
    progress::cooldown( 1, 100ms, 1100ms );
    CHECK( progress::get( 1 ) == 0.f );
    progress::begin_step( 600ms );
    REQUIRE( progress::get( 1 ) == .5f );
    SDL_Surface *surface = SDL_CreateSurface( 120, 80, SDL_PIXELFORMAT_RGBA32 );
    REQUIRE( surface );
    on_out_of_scope release( [&] { SDL_DestroySurface( surface ); } );
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer( surface );
    REQUIRE( renderer );
    on_out_of_scope close( [&] { SDL_DestroyRenderer( renderer ); } );
    fp3d_attack_bar::draw( renderer, { 0, 0, 120, 80 }, 60, 40, 64, progress::get( 1 ) );
    SDL_RenderPresent( renderer );
    Uint8 r, g, b, a;
    REQUIRE( SDL_ReadSurfacePixel( surface, 50, 49, &r, &g, &b, &a ) );
    CHECK( r == 57 );
    CHECK( g == 160 );
    CHECK( b == 255 );
    REQUIRE( SDL_ReadSurfacePixel( surface, 70, 49, &r, &g, &b, &a ) );
    CHECK( b == 42 );
    SDL_SetRenderDrawColor( renderer, 0, 0, 0, 255 );
    SDL_RenderClear( renderer );
    fp3d_attack_bar::draw_creature( renderer, { 0, 0, 120, 80 }, 60, 40, 64, .5f, false );
    SDL_RenderPresent( renderer );
    REQUIRE( SDL_ReadSurfacePixel( surface, 50, 46, &r, &g, &b, &a ) );
    CHECK( b == 0 );
    fp3d_attack_bar::draw_creature( renderer, { 0, 0, 120, 80 }, 60, 40, 64, .5f, true );
    SDL_RenderPresent( renderer );
    REQUIRE( SDL_ReadSurfacePixel( surface, 50, 46, &r, &g, &b, &a ) );
    CHECK( r == 255 );
    CHECK( g == 184 );
    REQUIRE( SDL_ReadSurfacePixel( surface, 68, 46, &r, &g, &b, &a ) );
    CHECK( b == 42 );
    fp3d_attack_bar::draw_creature( renderer, { 0, 0, 120, 80 }, 60, 40, 64, .9f, true );
    SDL_RenderPresent( renderer );
    REQUIRE( SDL_ReadSurfacePixel( surface, 68, 46, &r, &g, &b, &a ) );
    CHECK( r == 246 );
    CHECK( g == 55 );
    progress::begin_step( 1100ms );
    CHECK_FALSE( progress::get( 1 ) );
}

TEST_CASE( "mini_lighter_does_not_require_sun_on_remote_maps", "[fp3d_drink][fp3d_ignition]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    const int mode = GENERATE( 1, 2, 3 );
    CAPTURE( mode );
    avatar &who = mode == 2 ? guest : host;
    const auto site = who.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( site, item( itype_id( "log" ) ) );
    here.build_map_cache( 0, true );
    item lighter( itype_id( "small_lighter" ) );
    lighter.ammo_set( itype_id( "butane" ), 6 );
    const auto *use = lighter.type->get_use( "firestarter" );
    REQUIRE( use );
    const auto *starter = dynamic_cast<const firestarter_actor *>( use->get_actor_ptr() );
    REQUIRE( starter );
    auto remote = std::make_unique<map>();
    const tripoint_bub_ms tile( 1, 1, 0 );
    CHECK( starter->light_mod( &get_map(), tile ) == 1.0f );
    CHECK( starter->light_mod( remote.get(), tile ) == 1.0f );
    firestarter_actor solar;
    solar.need_sunlight = true;
    CHECK( solar.light_mod( &get_map(), tripoint_bub_ms( 65, 65, -1 ) ) == 0.0f );
    who.set_wielded_item( lighter );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode >= 2 ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode >= 2 ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    auto tool = who.get_wielded_item();
    REQUIRE( tool );
    REQUIRE( starter->use( &who, *tool, site ).value_or( -1 ) == 0 );
    REQUIRE( who.activity.id() == activity_id( "ACT_START_FIRE" ) );
    for( int i = 0; i < 100 && who.activity; ++i ) {
        sim.step( 50ms, {} );
    }
    CHECK( here.get_field( site, fd_fire ) != nullptr );
    CHECK( tool->ammo_remaining() == 5 );
}

TEST_CASE( "guest_wear_follows_only_the_original_ground_item_across_refresh", "[guest_refresh]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    const tripoint_bub_ms tile( 64, 65, 0 );
    guest.setpos( here, tile );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope reset( [&] { tracker.set_continuous_projection( previous ); } );
    const itype_id bag( "backpack" );
    here.add_item( tile, item( bag ) ).realtime_item_id = 87531;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( panel.details.size() == 1 );
    panel.request( 0, "wear" );
    const bool replaced = GENERATE( true, false );
    if( replaced ) {
        here.i_clear( tile );
        here.add_item( tile, item( bag ) ).realtime_item_id = 87532;
    }
    guest.set_wielded_item( item( itype_id( "rock" ) ) );
    REQUIRE_FALSE( server.handle( guest, here, "items:0" ).empty() );
    REQUIRE( server.item_revision > panel.item_revision );
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
    CHECK( reply.feedback.empty() == !replaced );
    CHECK( guest.is_wearing( bag ) == !replaced );
    CHECK( here.i_at( tile ).empty() == !replaced );
    CHECK_FALSE( get_avatar().is_wearing( bag ) );
    CHECK( std::any_of( reply.details.begin(), reply.details.end(), []( const auto &d ) {
        return d.sprite == "backpack" && d.worn;
    } ) == !replaced );
}

TEST_CASE( "local_equipment_maintenance_in_solo_and_host_sessions", "[maintenance_menu]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    const bool mode = GENERATE( false, true );
    REQUIRE( host.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    SECTION( "eject and reload the chosen battery" ) {
        item device( itype_id( "electrohack" ) );
        item cell( itype_id( "medium_battery_cell" ) );
        cell.ammo_set( cell.ammo_default(), 37 );
        REQUIRE( device.put_in( cell, pocket_type::MAGAZINE_WELL ).success() );
        host.set_wielded_item( device );
        auto loc = host.get_wielded_item();
        REQUIRE( fp3d_inventory::remove_cell( loc, host, here ) );
        REQUIRE_FALSE( loc->magazine_current() );
        for( const auto &source : host.all_items_loc() ) {
            if( source->is_battery() ) {
                CHECK( source->ammo_remaining() == 37 );
                fp3d_inventory::operation op;
                op.kind = fp3d_inventory::operation_kind::use;
                op.items.emplace_back( source, 1 );
                op.destination = loc;
                op.use_method = fp3d_inventory::reload_from_inventory;
                REQUIRE( fp3d_inventory::start_realtime_inventory_reload( op, host, here ) );
                return;
            }
        }
        FAIL( "ejected cell missing" );
    }
    SECTION( "wash only the selected item" ) {
        item jug( itype_id( "jug_plastic" ) );
        item water( itype_id( "water_clean" ), calendar::turn, 12 );
        water.set_item_temperature( units::from_kelvin( 295 ) );
        REQUIRE( jug.put_in( water, pocket_type::CONTAINER ).success() );
        host.set_wielded_item( jug );
        REQUIRE( host.i_add( item( itype_id( "soap" ), calendar::turn, 3 ) ) );
        REQUIRE( host.i_add( item( itype_id( "wash_kit" ) ) ) );
        item shirt( itype_id( "tshirt" ) );
        shirt.set_flag( flag_id( "FILTHY" ) );
        auto dirty = host.i_add( shirt );
        REQUIRE( fp3d_inventory::wash_one( dirty, host, here ) );
        REQUIRE( host.activity.targets.size() == 2 );
        CHECK( host.activity.targets.front() == dirty );
    }
}

TEST_CASE( "Vehicle mounts share both edge vertices through a turn", "[vehicle_seams]" )
{
    for( int degree = 0; degree < 360; degree++ ) {
        const double angle = degree * .017453292519943295;
        const auto corner = [&]( int x, int y, double u, double v ) {
            return fp3d_vehicle_tile::corner( 324.25, 560.125, 47, 47, x, y,
                                             std::cos( angle ), std::sin( angle ), u, v );
        };
        for( double side : { -.5, .5 } ) {
            CHECK( corner( -1, 3, side, -.5 ) == corner( 0, 3, side, .5 ) );
            CHECK( corner( -1, 3, .5, side ) == corner( -1, 4, -.5, side ) );
        }
    }
}

TEST_CASE( "Survival inventory acts on one chosen vessel or garment",
           "[mp_purify][mp_clothing][disassembly_native]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87353 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    const int mode = GENERATE( 0, 1, 2 );
    CAPTURE( mode );
    avatar &who = mode == 2 ? guest : host;
    REQUIRE( who.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    sim.set_room_work_clock( true );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    inventory_session server;
    inventory_snapshot panel;
    const auto row = [&]( const item_location &loc ) {
        const auto found = std::find_if( panel.details.begin(), panel.details.end(),
        [&]( const auto &d ) { return d.id && d.id == loc->realtime_item_id; } );
        REQUIRE( found != panel.details.end() );
        return static_cast<int>( found - panel.details.begin() );
    };
    SECTION( "tablets" ) {
        auto tablet = who.i_add( item( itype_id( "pur_tablets" ) ) );
        REQUIRE( tablet );
        const int amount = GENERATE( 2, 6 );
        CAPTURE( amount );
        item vessel( itype_id( amount == 6 ? "bottle_twoliter" : "bottle_plastic" ) );
        item water( itype_id( "water" ), calendar::turn, amount );
        water.set_item_temperature( units::from_kelvin( 295 ) );
        REQUIRE( vessel.put_in( water, pocket_type::CONTAINER ).success() );
        auto bottle = who.i_add( vessel );
        auto other = here.add_item_or_charges_ret_loc( who.pos_bub( here ), vessel );
        REQUIRE( bottle );
        REQUIRE( other );
        tablet->realtime_item_id = 87601;
        bottle->realtime_item_id = 87602;
        other->realtime_item_id = 87603;
        REQUIRE( fp3d_inventory::untreated_water( bottle, who, here ) == amount );
        if( amount == 6 ) {
            std::string feedback;
            REQUIRE_FALSE( fp3d_inventory::purify( who, here, tablet, bottle, feedback ) );
            CHECK( feedback.find( '2' ) != std::string::npos );
            REQUIRE( tablet );
            REQUIRE( fp3d_inventory::untreated_water( bottle, who, here ) == 6 );
            REQUIRE( who.i_add( item( itype_id( "pur_tablets" ) ) ) );
        }
        bool stale = false;
        if( mode == 2 ) {
            REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
            const int slot = row( bottle );
            REQUIRE( panel.details[slot].untreated_water == amount );
            panel.request( row( tablet ), "purify", slot );
            REQUIRE_FALSE( panel.pending.empty() );
            stale = GENERATE( false, true );
            if( stale ) {
                bottle->only_item().charges = 1;
            }
            server.next_request = {};
            inventory_snapshot reply;
            REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
            CAPTURE( reply.feedback );
            CHECK( static_cast<bool>( tablet ) == stale );
        } else {
            fp3d_inventory::operation op;
            op.kind = fp3d_inventory::operation_kind::use;
            op.use_method = fp3d_inventory::purify_selected;
            op.items.emplace_back( tablet, 1 );
            op.destination = bottle;
            std::string error;
            const bool started = fp3d_inventory::execute( op, who, here, &error );
            INFO( error );
            REQUIRE( started );
            CHECK_FALSE( tablet );
        }
        CHECK( bottle->only_item().typeId() == itype_id( stale ? "water" : "water_purifying" ) );
        CHECK( other->only_item().typeId() == itype_id( "water" ) );
        if( !stale ) {
            CHECK( bottle->only_item().charges == amount );
            CHECK( who.crafting_inventory().count_item( itype_id( "pur_tablets" ) ) == 0 );
        }
    }
    SECTION( "leather apron uses its full recipe time before world speed and assistance" ) {
        WORLD world( "apron work" );
        world.load_options( json_loader::from_string( R"([
            {"name":"WORLD_SIMULATION_MODE","value":"modern_realtime"},
            {"name":"REALTIME_INTERACTION_RATE","value":"100"}
        ])" ).get_array() );
        restore_on_out_of_scope restore_world( world_generator->active_world );
        world_generator->active_world = &world;
        REQUIRE( interaction_rate() == 100 );
        REQUIRE( who.i_add( item( itype_id( "scissors" ) ) ) );
        REQUIRE( who.i_add( item( itype_id( "utility_knife_folding" ) ) ) );
        // Let both avatars recalculate their equipment and speed before
        // measuring a constant-speed run, just as after entering the world.
        for( int step = 0; step < 20; ++step ) {
            sim.step( 50ms, {} );
        }
        const itype_id apron( "apron_leather" );
        auto target = here.add_item_or_charges_ret_loc( who.pos_bub( here ), item( apron ) );
        REQUIRE( target );
        target->realtime_item_id = 87606;
        if( mode == 2 ) {
            REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
            panel.request( row( target ), "disassemble" );
            server.next_request = {};
            inventory_snapshot reply;
            REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
            INFO( reply.feedback );
            REQUIRE( guest.activity );
        } else {
            fp3d_inventory::operation op;
            op.kind = fp3d_inventory::operation_kind::disassemble;
            op.items.emplace_back( target, 1 );
            REQUIRE( fp3d_inventory::execute( op, who, here ) );
        }
        const auto *job = dynamic_cast<const disassemble_activity_actor *>( who.activity.get_actor() );
        REQUIRE( job );
        item_location work = job->target;
        REQUIRE( work );
        const auto original = recipe_dictionary::get_uncraft( apron ).time_to_craft_moves(
                                  who, recipe_time_flag::ignore_proficiencies );
        REQUIRE( original == to_moves<int>( 7_hours ) );
        CHECK( realtime::work_time_text( original ) == realtime::real_seconds( 8750ms ) );
        const auto location = work.pos_bub( here );
        const float bench = who.workbench_crafting_speed_multiplier( *work, location );
        const float speed = who.crafting_speed_multiplier( *work, location, true, bench );
        const int moves = who.get_speed() * who.exertion_adjusted_move_multiplier( job->exertion_level() );
        const int increment = std::round( moves * speed * 10000000.0 / original );
        REQUIRE( increment > 0 );
        const int turns = ( 10000000 + increment - 1 ) / increment;
        // Each 50 ms tick at 100x advances 144 native seconds for one worker.
        constexpr int single = 144;
        const auto solo = 50ms * ( ( turns + single - 1 ) / single );
        REQUIRE( sim.remaining_for( who ) == solo );
        // The authority assigns a work ID on the first step. The helper
        // joins only after the owner has paid the first tick.
        sim.step( 50ms, {} );
        REQUIRE( work );
        CHECK( work->item_counter == increment * single );
        avatar &helper = mode == 2 ? host : guest;
        if( mode ) {
            REQUIRE( sim.assist( helper, { who.realtime_entity_id(), sim.work_for( who ).work } ) );
        }
        const int per_tick = single * ( mode ? 2 : 1 );
        const auto expected = 50ms * ( ( turns - single + per_tick - 1 ) / per_tick );
        const auto hud = fp3d_hud::room_activity_status( sim, who, here );
        REQUIRE( hud );
        CHECK( hud->remaining == fp3d_hud::format_remaining( expected ) );
        if( mode ) {
            const auto other = fp3d_hud::room_activity_status( sim, helper, here );
            REQUIRE( other );
            CHECK( other->remaining == hud->remaining );
        }
        sim.step( 50ms, {} );
        REQUIRE( work );
        CHECK( work->item_counter == increment * ( single + per_tick ) );
        CHECK( sim.remaining_for( who ) == expected - 50ms );
        who.cancel_activity();

        // Resume a near-finished piece without help. Cancellation must not
        // change the recipe cost or retain the old crew.
        REQUIRE( work );
        work->item_counter = 10000000 - increment * single * 50;
        REQUIRE( fp3d_inventory::start_disassembly( who, here, work, 0, 1 ) );
        REQUIRE( sim.remaining_for( who ) == 2500ms );
        for( int step = 0; step < 49; ++step ) {
            const int before = work->item_counter;
            sim.step( 50ms, {} );
            REQUIRE( work );
            CAPTURE( step, moves, speed, who.get_speed(), work->item_counter - before );
            REQUIRE( work->item_counter - before == increment * single );
        }
        REQUIRE( who.activity );
        CHECK( sim.remaining_for( who ) == 50ms );
        sim.step( 50ms, {} );
        CHECK_FALSE( who.activity );
        CHECK_FALSE( work );
    }
    SECTION( "clothing" ) {
        const itype_id type( GENERATE( "gloves_leather", "pants_faux_fur" ) );
        CAPTURE( type.str() );
        auto target = who.i_add( item( type ) );
        auto other = here.add_item_or_charges_ret_loc( who.pos_bub( here ), item( type ) );
        REQUIRE( target );
        REQUIRE( other );
        target->realtime_item_id = 87604;
        other->realtime_item_id = 87605;
        REQUIRE_FALSE( target->is_disassemblable() );
        REQUIRE( fp3d_inventory::can_start_disassembly( *target ) );
        REQUIRE_FALSE( fp3d_inventory::start_disassembly( who, here, target, 0, 1 ) );
        REQUIRE( target );
        auto scissors = who.i_add( item( itype_id( "scissors" ) ) );
        REQUIRE( scissors );
        if( mode == 2 ) {
            REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
            const int slot = row( target );
            REQUIRE( ( panel.details[slot].actions & inventory_snapshot::detail::disassemble ) != 0 );
            panel.request( slot, "disassemble" );
            server.next_request = {};
            inventory_snapshot reply;
            REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
            INFO( reply.feedback );
            REQUIRE( guest.activity );
        } else {
            fp3d_inventory::operation op;
            op.kind = fp3d_inventory::operation_kind::disassemble;
            op.items.emplace_back( target, 1 );
            REQUIRE( fp3d_inventory::execute( op, who, here ) );
        }
        REQUIRE( who.activity.id() == activity_id( "ACT_LONGSALVAGE" ) );
        const auto *use = scissors->get_use( "salvage" );
        REQUIRE( use );
        const auto *method = dynamic_cast<const salvage_actor *>( use->get_actor_ptr() );
        REQUIRE( method );
        const int native = method->time_to_cut_up( *target );
        CHECK( who.activity.moves_total == std::max( 1, native ) );
        const bool cancel = GENERATE( false, true );
        if( cancel ) {
            scissors.remove_item();
        }
        for( int tick = 0; tick < 2000 && who.activity; ++tick ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( who.activity );
        CHECK( static_cast<bool>( target ) == cancel );
        CHECK( other );
        if( !cancel ) {
            CHECK( here.i_at( who.pos_bub( here ) ).size() > 1 );
        }
    }
}

TEST_CASE( "open_soda_can_drinks_in_hand_or_after_ground_drop", "[fp3d_drink][guest_refresh]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    const int mode = GENERATE( 0, 1, 2 );
    const bool drop = GENERATE( false, true );
    CAPTURE( mode, drop );
    avatar &who = mode == 2 ? guest : host;
    const auto tile = who.pos_bub( here );
    item can( itype_id( "can_drink" ) );
    item soda( itype_id( "cola" ), calendar::turn, 1 );
    soda.set_item_temperature( units::from_kelvin( 295 ) );
    REQUIRE( can.put_in( soda, pocket_type::CONTAINER ).success() );
    can.realtime_item_id = 87520;
    who.set_wielded_item( can );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    REQUIRE( would_spill_on_stow( *who.get_wielded_item() ) );
    if( mode == 2 ) {
        inventory_session server;
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        const auto row = []( const inventory_snapshot &menu ) {
            const auto it = std::find_if( menu.details.begin(), menu.details.end(),
            []( const auto &r ) { return r.sprite == "can_drink"; } );
            REQUIRE( it != menu.details.end() );
            REQUIRE( ( it->actions & inventory_snapshot::detail::drink ) != 0 );
            return it - menu.details.begin();
        };
        inventory_snapshot ground;
        if( drop ) {
            panel.request( row( panel ), "drop", 1 );
            server.next_request = {};
            REQUIRE( ground.read( server.handle( guest, here, panel.pending ) ) );
            REQUIRE_FALSE( guest.get_wielded_item() );
            REQUIRE( here.i_at( tile ).size() == 1 );
        }
        auto &shown = drop ? ground : panel;
        shown.request( row( shown ), "consume" );
        here.add_item( tile, item( itype_id( "rock" ) ) ).realtime_item_id = 87522;
        REQUIRE_FALSE( server.handle( guest, here, "items:0" ).empty() );
        REQUIRE( server.item_revision > shown.item_revision );
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, shown.pending ) ) );
        INFO( reply.feedback );
        REQUIRE( reply.activity_started );
    } else {
        if( drop ) {
            fp3d_inventory::operation place;
            place.kind = fp3d_inventory::operation_kind::drop;
            place.items.emplace_back( who.get_wielded_item(), 1 );
            REQUIRE( fp3d_inventory::execute( place, who, here ) );
            process_activity( who );
            REQUIRE_FALSE( who.get_wielded_item() );
            REQUIRE( here.i_at( tile ).size() == 1 );
        }
        fp3d_inventory::operation use;
        use.kind = fp3d_inventory::operation_kind::use;
        use.items.emplace_back( drop ? item_location( map_cursor( tile ), &*here.i_at( tile ).begin() ) :
                                who.get_wielded_item(), 1 );
        use.use_method = fp3d_inventory::drink_contents;
        REQUIRE( fp3d_inventory::execute( use, who, here ) );
    }
    REQUIRE( who.activity.id() == activity_id( "ACT_CONSUME" ) );
    for( int i = 0; i < 2000 && who.activity; ++i ) {
        sim.step( std::chrono::milliseconds( 50 ), {} );
    }
    REQUIRE_FALSE( who.activity );
    if( drop ) {
        const auto pile = here.i_at( tile );
        CHECK( std::any_of( pile.begin(), pile.end(), []( const item &it ) {
            return it.typeId() == itype_id( "can_drink" ) && it.empty();
        } ) );
    } else {
        REQUIRE( who.get_wielded_item() );
        CHECK( who.get_wielded_item()->empty() );
    }
}

TEST_CASE( "guest_can_move_a_held_open_cup_of_gelatin", "[fp3d_drink]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item cup( itype_id( "cup_plastic" ) );
    item dessert( itype_id( "gelatin_dessert_vegan" ), calendar::turn );
    dessert.set_item_temperature( units::from_kelvin( 295 ) );
    REQUIRE( cup.put_in( dessert, pocket_type::CONTAINER ).success() );
    guest.set_wielded_item( cup );
    here.build_map_cache( 0, true );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    on_out_of_scope detach( [&] { sim.detach_guest( player_id{ 2 } ); } );
    REQUIRE_FALSE( would_spill_on_stow( cup ) );
    item water( itype_id( "cup_plastic" ) );
    REQUIRE( water.put_in( item( itype_id( "water" ), calendar::turn, 1 ), pocket_type::CONTAINER ).success() );
    CHECK( would_spill_on_stow( water ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto index = [&]( const std::string &id ) {
        const auto row = std::find_if( panel.details.begin(), panel.details.end(),
        [&]( const auto &d ) { return d.sprite == id; } );
        REQUIRE( row != panel.details.end() );
        return row - panel.details.begin();
    };
    const auto src = index( "cup_plastic" );
    const auto dest = index( "backpack" );
    REQUIRE( ( panel.details[src].actions & inventory_snapshot::detail::food ) != 0 );
    const std::string verb = GENERATE( "drop", "insert", "consume" );
    CAPTURE( verb );
    const bool drop = verb == "drop";
    if( verb == "consume" ) {
        const auto options = fp3d_inventory::use_options( guest.get_wielded_item(), guest, here, true );
        REQUIRE( std::any_of( options.begin(), options.end(), []( const auto &option ) {
            return option.enabled && option.method == fp3d_inventory::drink_contents;
        } ) );
        panel.request( src, "consume" );
    } else if( drop ) {
        panel.request( src, "drop", 1 );
    } else {
        REQUIRE_FALSE( panel.details[dest].pockets.empty() );
        const auto pocket = panel.view.groups.at( panel.details[dest].pockets.front() ).pocket_index;
        panel.request( src, "insert", dest, pocket );
    }
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
    INFO( reply.feedback );
    CHECK( reply.feedback.empty() );
    if( verb == "consume" ) {
        REQUIRE( reply.activity_started );
        for( int i = 0; i < 2000 && guest.activity; ++i ) {
            sim.step( std::chrono::milliseconds( 50 ), {} );
        }
        REQUIRE_FALSE( guest.activity );
        REQUIRE( guest.get_wielded_item() );
        CHECK( guest.get_wielded_item()->typeId() == itype_id( "cup_plastic" ) );
        CHECK( guest.get_wielded_item()->empty() );
        CHECK_FALSE( host.get_wielded_item() );
        return;
    }
    REQUIRE_FALSE( guest.get_wielded_item() );
    CHECK( here.i_at( guest.pos_bub( here ) ).size() == ( drop ? 1 : 0 ) );
    CHECK( guest.has_amount( itype_id( "gelatin_dessert_vegan" ), 1 ) == !drop );
}

TEST_CASE( "drink_from_a_sealed_can_without_wielding_it", "[fp3d_drink]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.name = "Drinker";
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    const int mode = GENERATE( 0, 1, 2, 3 );
    const std::string kind = GENERATE( "beer", "cola", "gelatin_dessert_vegan", "fish_canned" );
    const bool solid = kind != "beer" && kind != "cola";
    const std::string vessel_id = kind == "fish_canned" ? "can_food" : solid ? "cup_plastic" : "can_drink";
    CAPTURE( mode, kind );
    avatar &who = mode == 2 ? guest : host;
    REQUIRE( who.wear_item( item( itype_id( "backpack" ) ), false ) );
    who.set_wielded_item( item( itype_id( "baton" ) ) );
    const auto hand = who.get_wielded_item();
    item serving( itype_id( kind ), calendar::turn, 1 );
    serving.set_item_temperature( units::from_kelvin( 295 ) );
    item vessel{ itype_id( vessel_id ) };
    REQUIRE( vessel.put_in( serving, pocket_type::CONTAINER ).success() );
    REQUIRE( vessel.get_all_contained_pockets().front()->seal() );
    auto can = who.i_add( vessel );
    REQUIRE( can );
    REQUIRE( can.has_parent() );
    can->realtime_item_id = 87353;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    std::optional<native_player_simulation> sim;
    const player_id remote{ 2 };
    if( mode ) {
        sim.emplace( *g, here, host, get_creature_tracker(), get_weather(),
                     get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    }
    if( mode >= 2 ) {
        REQUIRE( sim->attach_guest( remote, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode >= 2 ) {
            sim->detach_guest( remote );
        }
    } );
    REQUIRE( fp3d_inventory::contained_serving( can, who ) );
    CHECK( static_cast<bool>( fp3d_inventory::contained_drink( can, who ) ) == !solid );
    REQUIRE( can->any_pockets_sealed() );
    const auto options = fp3d_inventory::use_options( can, who, here, mode != 0 );
    REQUIRE( std::any_of( options.begin(), options.end(), []( const auto &o ) {
        return o.enabled && o.method == fp3d_inventory::drink_contents;
    } ) );
    if( mode == 2 ) {
        inventory_session server;
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        auto row = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &d ) {
            return d.sprite == vessel_id;
        } );
        REQUIRE( row != panel.details.end() );
        REQUIRE( ( row->actions & ( solid ? inventory_snapshot::detail::food : inventory_snapshot::detail::drink ) ) != 0 );
        panel.request( row - panel.details.begin(), "consume" );
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
        REQUIRE( reply.activity_started );
    } else {
        fp3d_inventory::operation action;
        action.kind = fp3d_inventory::operation_kind::use;
        action.items.emplace_back( can, 1 );
        action.use_method = fp3d_inventory::drink_contents;
        REQUIRE( fp3d_inventory::execute( action, who, here ) );
    }
    REQUIRE( who.activity.id() == activity_id( "ACT_CONSUME" ) );
    REQUIRE( can->any_pockets_sealed() );
    SECTION( "cancel leaves the original seal and serving intact" ) {
        who.cancel_activity();
        CHECK( can->any_pockets_sealed() );
        CHECK( can->only_item().count() == 1 );
    }
    SECTION( "finish leaves an empty can and applies the native effect" ) {
        if( mode == 2 ) {
            for( int i = 0; i < 2000 && who.activity; ++i ) {
                sim->step( 50ms, {} );
            }
        } else {
            who.activity.moves_left = 0;
            who.activity.do_turn( who );
        }
        REQUIRE( can );
        CHECK( can->empty() );
        CHECK_FALSE( can->any_pockets_sealed() );
        CHECK( who.has_effect( efftype_id( "drunk" ) ) == ( kind == "beer" ) );
        if( mode == 2 ) {
            CHECK_FALSE( host.has_effect( efftype_id( "drunk" ) ) );
        }
    }
    CHECK( who.get_wielded_item() == hand );
}

TEST_CASE( "guest_mission_giver_approaches_and_rewards_the_actual_assignee",
           "[mp_mission][mp_turnin]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 55, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 85286 ) );
    guest.setpos( here, tripoint_bub_ms( 75, 65, 0 ) );
    npc &giver = spawn_npc( point_bub_ms( 65, 65 ), "test_talker" );
    giver.set_fac( faction_id( "no_faction" ) );
    giver.set_attitude( NPCATT_NULL );
    giver.set_mission( NPC_MISSION_NULL );
    giver.chatbin.clear_all();
    giver.chatbin.first_topic = "TALK_MISSION_LIST";
    giver.chatbin.talk_friend = "TALK_MISSION_LIST";
    const on_out_of_scope clear( [&] {
        giver.chatbin.clear_all();
        guest.reset_all_missions();
        host.reset_all_missions();
        mission::clear_all();
        clear_npcs();
    } );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    SECTION( "a guest chooses a completed job even with a harder job and a host assignment" ) {
        guest.setpos( here, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        auto *local = mission::reserve_new( mission_type_id( "MISSION_GET_DEPUTY_BADGE" ), giver.getID() );
        auto *hard = mission::reserve_new( mission_type_id( "MISSION_KILL_100_Z" ), giver.getID() );
        auto *ready = mission::reserve_new( mission_type_id( "MISSION_GET_DEPUTY_BADGE" ), giver.getID() );
        local->assign( host );
        hard->assign( guest );
        ready->assign( guest );
        giver.chatbin.missions_assigned = { local, hard, ready };
        giver.chatbin.mission_selected = local;
        item badge( itype_id( "badge_deputy" ) );
        REQUIRE( guest.wield( badge ) );
        REQUIRE( ready->is_complete( giver.getID() ) );
        inventory_session server;
        inventory_snapshot page;
        REQUIRE( page.read( server.handle( guest, here, "open" ) ) );
        const auto rpc = [&]( int step, const std::string &action, int option = -1 ) {
            server.next_request = {};
            return server.handle( guest, here, dialogue_request( page.revision, step, action, option,
                                  giver.getID().get_value() ) );
        };
        const auto wire = rpc( 0, "start" );
        REQUIRE( wire.find( "talk:{" ) == 0 );
        const auto response = json_loader::from_string( wire.substr( 5 ) ).get_object();
        response.allow_omitted_members();
        const auto lines = response.get_string_array( "lines" );
        int choice = -1;
        for( size_t i = 0; i < lines.size(); ++i ) {
            if( lines[i].find( ready->get_type().tname() ) != std::string::npos ) {
                CHECK( choice == -1 );
                choice = static_cast<int>( i );
            }
        }
        REQUIRE( choice >= 0 );
        REQUIRE( rpc( 1, "CONFIRM", choice ).find( "talk:{" ) == 0 );
        REQUIRE( rpc( 2, "CONFIRM", 0 ).find( "talk:{" ) == 0 );
        CHECK( guest.get_completed_missions() == std::vector<mission *>{ ready } );
        CHECK( guest.get_active_missions() == std::vector<mission *>{ hard } );
        CHECK( host.get_active_missions() == std::vector<mission *>{ local } );
        CHECK( giver.chatbin.mission_selected == local );
    }
    SECTION( "a guest downloads and turns in mission software from their own USB drive" ) {
        auto *job = mission::reserve_new( mission_type_id( "MISSION_GET_SOFTWARE" ), giver.getID() );
        // Restore the placed terminal's mission without generating a random city.
        job->deserialize( json_loader::from_string(
                              R"({"type_id":"MISSION_GET_SOFTWARE","item_id":"software_useless","target":[0,0,0]})"
                          ).get_object() );
        job->assign( guest );
        giver.chatbin.missions_assigned.push_back( job );
        computer terminal( "Mission", 0, guest.pos_abs() );
        terminal.add_option( "Retrieve", COMPACT_DOWNLOAD_SOFTWARE, 0 );
        terminal.set_mission( job->get_id() );
        item drive( itype_id( "usb_drive" ) );
        REQUIRE( host.wield( drive ) );
        REQUIRE( guest.wield( drive ) );
        computer_session other( terminal, host );
        other.visitor_command( 0, "Retrieve" );
        CHECK_FALSE( host.has_mission_item( job->get_id() ) );
        computer_session session( terminal, guest );
        REQUIRE( session.visitor_options() == std::vector<std::string>{ "Retrieve" } );
        const auto feedback = session.visitor_command( 0, "Retrieve" );
        INFO( feedback );
        REQUIRE( guest.has_mission_item( job->get_id() ) );
        REQUIRE( job->is_complete( giver.getID() ) );
        job->wrap_up();
        CHECK( guest.get_completed_missions() == std::vector<mission *>{ job } );
        CHECK_FALSE( guest.has_mission_item( job->get_id() ) );
        CHECK( host.has_amount( itype_id( "usb_drive" ), 1 ) );
    }
    SECTION( "the shelter terminal keeps the guest's existing target and leaves host missions alone" ) {
        auto *job = mission::reserve_new( mission_type_id( "MISSION_REACH_REFUGEE_CENTER" ), character_id() );
        job->assign( guest, guest.pos_abs_omt() );
        computer terminal( "Shelter", 0, guest.pos_abs() );
        terminal.add_eoc( effect_on_condition_id( "EOC_REFUGEE_CENTER_COMPUTER" ) );
        terminal.add_chat_topic( "COMP_REFUGEE_CENTER_MAIN" );
        computer_session session( terminal, guest );
        const auto options = session.visitor_options();
        REQUIRE( options.size() == 2 );
        const auto result = session.visitor_command( 1, options[1] );
        CHECK( result.find( "REFUGEE CENTER FOUND" ) != std::string::npos );
        CHECK( guest.get_active_missions() == std::vector<mission *>{ job } );
        CHECK( host.get_active_missions().empty() );
    }
    SECTION( "guest starts a conversation through glass using the selected entity" ) {
        guest.setpos( here, tripoint_bub_ms( 68, 65, 0 ) );
        guest.recalc_sight_limits();
        here.ter_set( tripoint_bub_ms( 67, 65, 0 ), ter_str_id( "t_wall_glass" ) );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( giver.realtime_entity_id() );
        REQUIRE( guest.sees( here, giver ) );
        inventory_session server;
        inventory_snapshot page;
        const auto request = std::string( R"({"verb":"companion","talk_now":true,"entity":)" ) +
                             std::to_string( giver.realtime_entity_id() ) + "}";
        REQUIRE( page.read( server.handle( guest, here, request ) ) );
        REQUIRE( page.selected_person == giver.getID().get_value() );
        REQUIRE( page.pending == dialogue_request( page.revision, 0, "start", -1, page.selected_person ) );
        server.next_request = {};
        REQUIRE( server.handle( guest, here, page.pending ).find( "talk:{" ) == 0 );
        here.ter_set( tripoint_bub_ms( 67, 65, 0 ), ter_str_id( "t_wall" ) );
        here.build_map_cache( 0, true );
        CHECK( server.check_talk( guest, here ).find( "talk:end:" ) == 0 );
    }
    SECTION( "guest NPC kills earn experience and appear only in the guest diary" ) {
        const int before = guest.kill_xp;
        const int local = g->get_kill_tracker().npc_kill_count();
        get_event_bus().send<event_type::character_kills_character>( guest.getID(), character_id( 85287 ),
                std::string( "Guest encounter" ) );
        CHECK( guest.kill_xp == before + 10 );
        CHECK( g->get_kill_tracker().npc_kill_count() == local );
        get_event_bus().send<event_type::character_kills_monster>( guest.getID(), mtype_id( "mon_zombie" ), 1 );
        const kill_tracker records( guest );
        CHECK( records.total_kill_count() == 2 );
        CHECK( records.guilt_kill_count( mtype_id( "mon_zombie" ) ) == 1 );
        std::string line = "<total_kills>";
        parse_tags( line, guest, giver );
        CHECK( line == "1" );
        line = "<total_kills>";
        parse_tags( line, host, giver );
        CHECK( line == std::to_string( g->get_kill_tracker().monster_kill_count() ) );
        inventory_session server;
        inventory_snapshot page_data;
        REQUIRE( page_data.read( server.handle( guest, here, "open" ) ) );
        CHECK( page_data.kills.at( "mon_zombie" ) == 1 );
        diary book;
        book.new_page( guest );
        std::ostringstream saved;
        book.serialize( saved );
        const auto data = json_loader::from_string( saved.str() ).get_object();
        data.allow_omitted_members();
        const auto page = data.get_array( "pages" ).get_object( 0 );
        page.allow_omitted_members();
        const auto names = page.get_array( "npc_kills" );
        REQUIRE( names.size() == 1 );
        CHECK( names.get_string( 0 ) == "Guest encounter" );
    }
    SECTION( "move east to the guest and cancel when the item or guest is gone" ) {
        // Bubble coordinates can straddle different overmap boundaries after a map shift.
        const bool across = GENERATE( true, false );
        const int west = here.get_bub( project_to<coords::ms>( giver.pos_abs_omt() ) ).x();
        const int x = west + ( across ? 18 : 6 );
        giver.setpos( here, tripoint_bub_ms( x, 65, 0 ) );
        guest.setpos( here, tripoint_bub_ms( x + 10, 65, 0 ) );
        host.setpos( here, tripoint_bub_ms( x - 10, 65, 0 ) );
        REQUIRE( ( giver.pos_abs_omt() != guest.pos_abs_omt() ) == across );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        auto *job = mission::reserve_new( mission_type_id( "MISSION_GET_DEPUTY_BADGE" ), giver.getID() );
        job->assign( guest );
        giver.chatbin.missions_assigned.push_back( job );
        item badge( itype_id( "badge_deputy" ) );
        REQUIRE( guest.wield( badge ) );
        REQUIRE( job->is_complete( giver.getID() ) );
        REQUIRE( giver.sees( here, guest ) );
        giver.set_moves( 100 );
        const auto action = giver.choose_realtime_action();
        REQUIRE( giver.get_attitude() == NPCATT_TALK );
        CHECK( giver.goal == ( across ? guest.pos_abs_omt() : tripoint_abs_omt::invalid ) );
        REQUIRE( action.walk );
        CHECK( action.walk->position.x() > giver.pos_abs().x() );
        guest.remove_weapon();
        giver.regen_ai_cache();
        CHECK( giver.get_attitude() != NPCATT_TALK );
        CHECK_FALSE( giver.maybe_get_value( "mp_mission_talk" ) );
        REQUIRE( guest.wield( badge ) );
        giver.regen_ai_cache();
        REQUIRE( giver.get_attitude() == NPCATT_TALK );
        sim.detach_guest( remote );
        giver.regen_ai_cache();
        CHECK( giver.get_attitude() != NPCATT_TALK );
        CHECK_FALSE( giver.maybe_get_value( "mp_mission_talk" ) );
    }
    SECTION( "the guest turns in a species hunt and receives the reward once" ) {
        guest.setpos( here, tripoint_bub_ms( 66, 65, 0 ) );
        guest.recalc_sight_limits();
        auto *job = mission::reserve_new( mission_type_id( "MISSION_KILL_100_Z" ), giver.getID() );
        giver.add_new_mission( job );
        inventory_session server;
        std::chrono::milliseconds elapsed{};
        const auto open = [&] {
            inventory_snapshot page;
            server.next_request = {};
            REQUIRE( page.read( server.handle( guest, here, "open", {}, elapsed ) ) );
            return page.revision;
        };
        auto rev = open();
        const auto rpc = [&]( int step, const std::string &action, int option = -1 ) {
            server.next_request = {};
            return server.handle( guest, here, dialogue_request( rev, step, action, option,
                                  giver.getID().get_value() ), {}, elapsed );
        };
        REQUIRE( rpc( 0, "start" ).find( "talk:{" ) == 0 );
        REQUIRE( rpc( 1, "CONFIRM", 0 ).find( "talk:{" ) == 0 );
        REQUIRE( rpc( 2, "CONFIRM", 0 ).find( "talk:{" ) == 0 );
        REQUIRE( job->get_assigned_player_id() == guest.getID() );
        CHECK( npc_orders::leader( giver ) == &guest );
        REQUIRE( rpc( 3, "QUIT" ).find( "talk:end:" ) == 0 );
        for( int i = 0; i < 99; ++i ) {
            get_event_bus().send<event_type::character_kills_monster>( guest.getID(), mtype_id( "mon_zombie" ), 1 );
        }
        get_event_bus().send<event_type::character_kills_monster>( host.getID(), mtype_id( "mon_zombie" ), 1 );
        CHECK_FALSE( job->is_complete( giver.getID() ) );
        get_event_bus().send<event_type::character_kills_monster>( guest.getID(), mtype_id( "mon_zombie_cop" ), 1 );
        REQUIRE( job->is_complete( giver.getID() ) );
        elapsed += std::chrono::seconds( 2 );
        rev = open();
        REQUIRE( rpc( 0, "start" ).find( "talk:{" ) == 0 );
        REQUIRE( rpc( 1, "CONFIRM", 0 ).find( "talk:{" ) == 0 );
        REQUIRE( guest.get_completed_missions() == std::vector<mission *>{ job } );
        CHECK( host.get_completed_missions().empty() );
        CHECK_FALSE( giver.is_following() );
        const int debt = npc_orders::opinion_for( giver, guest ).owed;
        const int local = giver.op_of_u.owed;
        const auto trade = rpc( 2, "CONFIRM", 1 );
        REQUIRE( trade.find( "\"trade\"" ) != std::string::npos );
        CHECK( rpc( 2, "CONFIRM", 1 ) == trade );
        CHECK( npc_orders::opinion_for( giver, guest ).owed == debt + job->get_value() );
        CHECK( giver.op_of_u.owed == local );
    }
}

TEST_CASE( "survival_placement_reaches_each_neighbor_without_touching_the_center",
           "[fp3d][place_nearby]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto tiles = fp3d_inventory::placement_tiles( you, here );
    REQUIRE( tiles.size() == 8 );
    for( const auto &tile : tiles ) {
        const auto p = here.get_bub( tile.position );
        REQUIRE( p != feet );
        REQUIRE( p.z() == feet.z() );
        CHECK_FALSE( tile.cargo );
        REQUIRE( here.i_at( p ).empty() );
        const auto stone = you.i_add( item( itype_id( "rock" ) ) );
        REQUIRE( stone );
        fp3d_inventory::operation move;
        move.kind = fp3d_inventory::operation_kind::place;
        move.destination_tile = tile.position;
        move.strict_destination = true;
        move.items.emplace_back( stone, 1 );
        REQUIRE( fp3d_inventory::execute( move, you, here ) );
        process_activity( you );
        CHECK( here.i_at( p ).size() == 1 );
        CHECK( here.i_at( feet ).empty() );
    }
    const auto wall = feet + tripoint_rel_ms::north;
    here.ter_set( wall, ter_str_id( "t_wall" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto updated = fp3d_inventory::placement_tiles( you, here );
    CHECK( std::none_of( updated.begin(), updated.end(), [&]( const auto &tile ) {
        return tile.position == here.get_abs( wall );
    } ) );
}

TEST_CASE( "guest_robot_controller_pages_preserve_the_selected_entity", "[mp_robot][mp_job_pages]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 57, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 85297 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    guest.set_skill_level( skill_id( "computer" ), 10 );
    item controller( itype_id( "test_peer_controller" ) );
    controller.ammo_set( itype_id( "battery" ), 12 );
    guest.set_wielded_item( controller );
    const auto device = guest.get_wielded_item();
    const int before = device->ammo_remaining( &guest );
    for( int i = 0; i < 67; ++i ) {
        const tripoint_bub_ms pos( 61 + i % 9, 61 + i / 9 + ( i / 9 >= 4 ? 1 : 0 ), 0 );
        spawn_test_monster( "mon_grocerybot", pos ).friendly = 0;
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    const auto send = [&]( const std::string &request ) {
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, request ) ) );
        return reply;
    };
    auto first = send( "open" );
    REQUIRE( first.robots.size() == 64 );
    REQUIRE( first.more_robots );
    const auto original = server.robots.targets;
    first.request( 0, "robot_page", 1 );
    auto second = send( first.pending );
    REQUIRE( second.open_controller == 0 );
    CHECK( second.robot_page == 1 );
    CHECK_FALSE( second.more_robots );
    REQUIRE( second.robots.size() == 3 );
    const auto target = server.robots.targets.front();
    CHECK( std::find( original.begin(), original.end(), target ) == original.end() );
    CHECK( device->ammo_remaining( &guest ) == before );
    SECTION( "go back" ) {
        second.request( 0, "robot_page", -1 );
        const auto back = send( second.pending );
        CHECK( back.robot_page == 0 );
        CHECK( server.robots.targets == original );
        CHECK( device->ammo_remaining( &guest ) == before );
    }
    SECTION( "control robot 65 without charging for navigation" ) {
        second.request( 0, "robot", 0 );
        send( second.pending );
        REQUIRE( guest.activity.id() == activity_id( "ACT_ROBOT_CONTROL" ) );
        CHECK( guest.activity.get_str_value( 1 ) == std::to_string( target.first ) );
        CHECK( device->ammo_remaining( &guest ) == before - 2 );
        guest.cancel_activity();
    }
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_pet_bag_keeps_the_selected_item_across_job_pages", "[mp_pet][mp_job_pages]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 67, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 85295 ) );
    guest.recalc_sight_limits();
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    for( int i = 0; i < 102; ++i ) {
        item pen( itype_id( "pen" ) );
        pen.set_var( "item_label", "Pen-" + std::to_string( i ) + "-end" );
        auto loc = guest.i_add( pen );
        REQUIRE( loc );
        loc->realtime_item_id = 88100 + i;
    }
    monster &pet = spawn_test_monster( "mon_dog", tripoint_bub_ms( 66, 65, 0 ) );
    pet.friendly = -1;
    pet.add_effect( efftype_id( "pet" ), 1_turns, true );
    pet.storage_item = cata::make_value<item>( itype_id( "backpack" ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    const auto page = [&]( int number ) {
        server.next_request = {};
        const auto reply = server.handle( guest, here, R"({"verb":"animal_jobs","request":2,"entity":)" +
                                          std::to_string( pet.realtime_entity_id() ) + ",\"page\":" +
                                          std::to_string( number ) + "}" );
        REQUIRE( reply.substr( 0, 7 ) == "animal:" );
        const auto data = json_loader::from_string( reply.substr( 7 ) ).get_object();
        data.allow_omitted_members();
        CHECK( data.get_int( "page" ) == number );
        CHECK( data.get_member( "entity" ).get_uint64() == pet.realtime_entity_id() );
        return data;
    };
    const auto first = page( 0 );
    REQUIRE( first.get_bool( "more" ) );
    CHECK( first.get_array( "rows" ).size() == 96 );
    const auto last = page( 1 );
    CHECK_FALSE( last.get_bool( "more" ) );
    const auto rows = last.get_array( "rows" );
    REQUIRE( rows.size() > 0 );
    REQUIRE( rows.get_array( 0 ).get_string( 0 ) == "stash" );
    const auto label = rows.get_array( 0 ).get_string( 1 );
    const auto start = [&]( int offer ) {
        server.next_request = {};
        const auto result = server.handle( guest, here, R"({"verb":"animal_job","request":3,"row":0,"offer":)" +
                                           std::to_string( offer ) + "}" );
        REQUIRE( result.substr( 0, 7 ) == "animal:" );
        const auto data = json_loader::from_string( result.substr( 7 ) ).get_object();
        data.allow_omitted_members();
        return data.get_bool( "started" );
    };
    CHECK_FALSE( start( first.get_int( "offer" ) ) );
    REQUIRE_FALSE( guest.activity );
    const auto before = pet.inv.size();
    REQUIRE( start( last.get_int( "offer" ) ) );
    REQUIRE( guest.activity );
    guest.activity.moves_left = 1;
    sim.step( std::chrono::milliseconds( 50 ), {} );
    REQUIRE( pet.inv.size() == before + 1 );
    CHECK( label.find( pet.inv.back().get_var( "item_label" ) ) != std::string::npos );
    CHECK_FALSE( host.activity );
}

TEST_CASE( "guest_can_page_documents_without_rebinding_a_file", "[mp_documents][mp_file_pages]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 85291 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    item tablet( itype_id( "eink_tablet_pc" ) );
    tablet.ammo_set( itype_id( "battery" ), 50 );
    tablet.set_browsed( true );
    guest.set_wielded_item( tablet );
    auto reader = guest.get_wielded_item();
    reader->realtime_item_id = 10104001;
    const itype_id type( "test_textbook_fabrication" );
    const auto add_book = [&]( item &device, int i ) {
        item book( type );
        book.set_var( "item_note", std::to_string( i ) );
        book.set_browsed( true );
        REQUIRE( device.put_in( book, pocket_type::E_FILE_STORAGE ).success() );
    };
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] {
        guest.cancel_activity();
        sim.detach_guest( remote );
    } );
    inventory_session server;
    const auto send = [&]( const std::string &payload ) {
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, payload ) ) );
        return reply;
    };
    SECTION( "study a paper book directly from the guest inventory" ) {
        using namespace std::chrono_literals;
        const skill_id skill( "fabrication" );
        const bool to_limit = GENERATE( false, true );
        const itype_id manual( "manual_fabrication" );
        auto book = guest.i_add( item( manual ) );
        REQUIRE( book );
        guest.clear_identified();
        host.clear_identified();
        guest.set_knowledge_level( skill, 0 );
        host.set_knowledge_level( skill, 3 );
        sim.set_room_work_clock( true );
        auto panel = send( "open" );
        const auto it = std::find( server.items.begin(), server.items.end(), book );
        REQUIRE( it != server.items.end() );
        const size_t index = it - server.items.begin();
        const inventory_menu menu( panel.details[index] );
        CHECK( menu.enabled & inventory_snapshot::detail::skim );
        REQUIRE( menu.enabled & inventory_snapshot::detail::study );
        panel.request( index, to_limit ? "study_limit" : "study" );
        send( panel.pending );
        REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
        guest.activity.moves_left = 1;
        sim.step( 50ms, {} );
        REQUIRE( guest.has_identified( manual ) );
        REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
        const auto progress = guest.activity.get_progress_message( guest );
        REQUIRE( progress );
        CHECK( progress->find( skill.obj().name() ) != std::string::npos );
        for( int i = 0; i < 300 && guest.activity; ++i ) {
            guest.activity.moves_left = 1;
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        CHECK( guest.get_knowledge_level( skill ) == ( to_limit ? 3 : 1 ) );
        CHECK_FALSE( host.activity );
        CHECK_FALSE( host.has_identified( manual ) );
        CHECK( host.get_knowledge_level( skill ) == 3 );
    }
    SECTION( "load a seventeenth device on demand" ) {
        add_book( *reader, 0 );
        for( int i = 1; i <= 16; ++i ) {
            item other( tablet );
            other.realtime_item_id = 10104001 + i;
            add_book( other, i );
            REQUIRE( guest.i_add( other ) );
        }
        auto panel = send( "open" );
        const auto it = std::find_if( panel.details.begin(), panel.details.end(), []( const auto &row ) {
            return row.document_page < 0;
        } );
        REQUIRE( it != panel.details.end() );
        const size_t idx = it - panel.details.begin();
        auto selected = server.items[idx];
        panel.request( idx, "document_page", 0 );
        const auto loaded = send( panel.pending );
        REQUIRE( loaded.open_documents );
        CHECK( server.items[*loaded.open_documents] == selected );
        CHECK_FALSE( loaded.details[*loaded.open_documents].ebooks.empty() );
    }
    SECTION( "separate read, transfer and erase ranges use fresh slots after a page turn" ) {
        auto storage = guest.i_add( item( itype_id( "memory_card" ) ) );
        REQUIRE( storage );
        storage->realtime_item_id = 10104002;
        storage->set_browsed( true );
        for( int i = 0; i < 66; ++i ) {
            add_book( *storage, i );
        }
        REQUIRE( storage->efiles().size() == 66 );
        auto panel = send( "open" );
        auto it = std::find( server.items.begin(), server.items.end(), reader );
        REQUIRE( it != server.items.end() );
        const size_t index = it - server.items.begin();
        const auto &row = panel.details[index];
        REQUIRE( row.more_documents );
        CHECK( row.ebooks.size() == 64 );
        REQUIRE( row.erase_files.size() == 64 );
        auto first = server.documents.at( index )[row.ebook_slot( 0 )].file;
        panel.request( index, "document_page", 1 );
        auto next = send( panel.pending );
        REQUIRE( next.open_documents == index );
        const auto &second = next.details[index];
        CHECK( second.document_page == 1 );
        // 66 books now yield 198 read choices but still only 66 erase slots.
        REQUIRE( second.ebooks.size() == 64 );
        REQUIRE( second.erase_files.size() == 2 );
        REQUIRE( second.more_documents );
        const int read_slot = second.ebook_slot( 0 );
        auto book = server.documents.at( index )[read_slot].file;
        REQUIRE( book );
        CHECK( first != book );
        SECTION( "study the final book without a matching erase slot" ) {
            next.request( index, "document_page", 1 );
            auto third = send( next.pending );
            REQUIRE( third.open_documents == index );
            REQUIRE( third.details[index].more_documents );
            REQUIRE( third.details[index].ebooks.size() == 64 );
            third.request( index, "document_page", 1 );
            auto last = send( third.pending );
            REQUIRE( last.open_documents == index );
            const auto &page = last.details[index];
            CHECK( page.document_page == 3 );
            REQUIRE( page.ebooks.size() == 6 );
            CHECK( page.erase_files.empty() );
            CHECK_FALSE( page.more_documents );
            const int slot = page.ebook_slot( 5 );
            const auto offer = server.documents.at( index ).at( slot );
            REQUIRE( offer.goal == reading_goal::book_limit );
            REQUIRE( offer.file );
            last.request( index, "document", slot );
            send( last.pending );
            REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
            REQUIRE_FALSE( guest.activity.targets.empty() );
            CHECK( guest.activity.targets.front() == offer.file );
            CHECK( storage->efiles().size() == 66 );
        }
        SECTION( "read the selected book" ) {
            next.request( index, "document", read_slot );
            send( next.pending );
            REQUIRE( guest.activity.id() == activity_id( "ACT_READ" ) );
            CHECK_FALSE( host.activity );
        }
        SECTION( "ordinary requests cannot delete" ) {
            next.request( index, "document", static_cast<int>( second.documents.size() ) );
            CHECK_FALSE( send( next.pending ).feedback.empty() );
            CHECK_FALSE( guest.activity );
            CHECK( storage->efiles().size() == 66 );
        }
        SECTION( "the previous page restores its original book and invalidates the old action" ) {
            next.request( index, "document_page", -1 );
            auto back = send( next.pending );
            REQUIRE( back.open_documents == index );
            CHECK( back.details[index].document_page == 0 );
            CHECK( server.documents.at( index )[back.details[index].ebook_slot( 0 )].file == first );
            next.pending.clear();
            next.request( index, "document", read_slot );
            CHECK_FALSE( send( next.pending ).feedback.empty() );
            CHECK_FALSE( guest.activity );
        }
    }
}

TEST_CASE( "guest_relic_uses_the_native_effect_on_its_owner_once", "[mp_item][mp_relic]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    avatar &host = get_avatar();
    map &here = get_map();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 85289 ) );
    guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    relic artifact;
    artifact.add_active_effect( fake_spell( spell_id( "test_spell_montage" ), true ) );
    relic_charge_info charge;
    charge.charges = charge.max_charges = 2;
    charge.charges_per_use = 1;
    artifact.overwrite_charge( charge );
    item object( itype_id( "rock" ) );
    object.overwrite_relic( artifact );
    guest.set_wielded_item( object );
    guest.get_wielded_item()->realtime_item_id = 85290;
    host.set_wielded_item( object );
    guest.set_stamina( 5000 );
    host.set_stamina( 4000 );
    guest.last_item = itype_id::NULL_ID();
    inventory_session server;
    const auto send = [&]( const std::string &request ) {
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, request ) ) );
        return reply;
    };
    auto menu = send( "open" );
    REQUIRE( menu.details.size() == 1 );
    SECTION( "an active effect without a safe target prevents the entire activation" ) {
        artifact.add_active_effect( fake_spell( spell_id( "test_peer_untargeted_extra" ), true ) );
        guest.get_wielded_item()->overwrite_relic( artifact );
        menu.request( 0, "use_options" );
        auto choices = send( menu.pending );
        REQUIRE( choices.use_choices.size() == 1 );
        CHECK_FALSE( choices.use_choices.front().enabled );
        choices.request( 0, "activate_relic" );
        CHECK_FALSE( send( choices.pending ).feedback.empty() );
        CHECK( guest.get_stamina() == 5000 );
        CHECK( guest.get_wielded_item()->relic_data->charges() == 2 );
    }
    SECTION( "charge lost between preview and activation" ) {
        menu.request( 0, "use_options" );
        auto choices = send( menu.pending );
        REQUIRE( choices.use_choices.size() == 1 );
        REQUIRE( choices.use_choices.front().enabled );
        charge.charges = 0;
        guest.get_wielded_item()->relic_data->overwrite_charge( charge );
        choices.request( 0, "activate_relic" );
        CHECK_FALSE( send( choices.pending ).feedback.empty() );
        CHECK( guest.get_stamina() == 5000 );
        CHECK( guest.get_wielded_item()->relic_data->charges() == 0 );
    }
    SECTION( "a fresh offer is required and replay cannot spend a second charge" ) {
        menu.request( 0, "activate_relic" );
        auto rejected = send( menu.pending );
        CHECK_FALSE( rejected.feedback.empty() );
        CHECK( guest.get_stamina() == 5000 );
        rejected.request( 0, "use_options" );
        auto choices = send( rejected.pending );
        REQUIRE( choices.use_index == 0 );
        REQUIRE( choices.use_choices.size() == 1 );
        const auto &choice = choices.use_choices.front();
        INFO( choice.description );
        REQUIRE( choice.enabled );
        REQUIRE( choice.method == "activate_relic" );
        choices.request( 0, choice.method );
        REQUIRE( send( choices.pending ).feedback.empty() );
        CHECK( guest.get_stamina() > 5000 );
        CHECK( guest.last_item == object.typeId() );
        const int after = guest.get_stamina();
        CHECK_FALSE( send( choices.pending ).feedback.empty() );
        CHECK( guest.get_stamina() == after );
        REQUIRE( guest.get_wielded_item() );
        CHECK( guest.get_wielded_item()->relic_data->charges() == 1 );
    }
    CHECK( host.get_stamina() == 4000 );
    CHECK( host.get_wielded_item()->relic_data->charges() == 2 );
}

TEST_CASE( "realtime gunmod work binds the exact carried modification", "[fp3d_gunmod]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    you.set_skill_level( skill_id( "gun" ), 5 );
    you.set_skill_level( skill_id( "pistol" ), 5 );
    REQUIRE( you.wear_item( item( itype_id( "debug_backpack" ) ), false ) );
    you.set_wielded_item( item( itype_id( "glock_19" ) ) );
    const auto gun = you.get_wielded_item();
    auto actual = you.i_add( item( itype_id( "rail_laser_sight" ) ) );
    auto spare = you.i_add( item( itype_id( "rail_laser_sight" ) ) );
    REQUIRE( gun );
    REQUIRE( actual );
    REQUIRE( spare );
    REQUIRE( actual != spare );
    actual->set_var( "test_install_identity", "carry" );
    spare->set_var( "test_install_identity", "choose" );
    REQUIRE( gun->is_gunmod_compatible( *actual ).success() );
    const auto offered = realtime::offer_gunmod( you, gun, actual );
    REQUIRE( offered );
    REQUIRE( offered->chance[0] == 100 );

    SECTION( "normal time and original finish consume only the selected copy" ) {
        REQUIRE( realtime::start_gunmod( you, gun, spare, 0, *offered ) );
        CHECK( you.activity.id().str() == "ACT_GUNMOD_ADD" );
        CHECK( you.activity.moves_total == to_moves<int>( spare->type->gunmod->install_time ) );
        CHECK( you.activity.moves_left > 0 );
        REQUIRE( you.activity.targets.size() == 2 );
        CHECK( you.activity.targets[0] == gun );
        CHECK( you.activity.targets[1] == spare );
        CHECK( realtime::valid_gunmod_installation( you, you.activity ) );
        you.activity.moves_left = 0;
        you.activity.do_turn( you );
        const item *installed = gun->gunmod_find( itype_id( "rail_laser_sight" ) );
        REQUIRE( installed );
        CHECK( installed->get_var( "test_install_identity" ) == "choose" );
        CHECK( actual.held_by( you ) );
        CHECK( actual->get_var( "test_install_identity" ) == "carry" );
    }
    SECTION( "unoffered methods, unconfirmed permanent flag and another inventory are refused" ) {
        CHECK_FALSE( realtime::start_gunmod( you, gun, actual, 99, *offered ) );
        CHECK_FALSE( realtime::start_gunmod( you, gun, actual, 1, *offered ) );
        auto altered = *offered;
        altered.permanent = !altered.permanent;
        CHECK_FALSE( realtime::start_gunmod( you, gun, actual, 0, altered ) );
        avatar other;
        clear_character( other );
        other.setID( character_id( 84831 ) );
        other.setpos( here, you.pos_bub( here ) + tripoint_rel_ms::east );
        other.set_wielded_item( item( itype_id( "rail_laser_sight" ) ) );
        CHECK_FALSE( realtime::offer_gunmod( you, gun, other.get_wielded_item() ) );
        CHECK_FALSE( realtime::start_gunmod( you, gun, other.get_wielded_item(), 0, *offered ) );
        CHECK_FALSE( you.activity );
        CHECK( gun->gunmods().empty() );
        CHECK( actual.held_by( you ) );
        CHECK( other.get_wielded_item() );
    }
    SECTION( "discarding the exact offered part cancels, without substituting a duplicate" ) {
        REQUIRE( realtime::start_gunmod( you, gun, actual, 0, *offered ) );
        auto lost = you.i_rem( &*actual );
        CHECK_FALSE( realtime::valid_gunmod_installation( you, you.activity ) );
        CHECK( spare.held_by( you ) );
        CHECK( gun->gunmods().empty() );
        you.cancel_activity();
    }
    const auto options = fp3d_inventory::use_options( actual, you, here, true );
    CHECK( std::none_of( options.begin(), options.end(), []( const auto &opt ) {
        return opt.method == "GUNMOD_ATTACH";
    } ) );
}

TEST_CASE( "guest firearm modification requests bind two inventory rows and a granted choice",
           "[fp3d_gunmod][guest_inventory]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    avatar &host = get_avatar();
    map &here = get_map();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 84832 ) );
    guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    guest.set_skill_level( skill_id( "gun" ), 5 );
    guest.set_skill_level( skill_id( "pistol" ), 5 );
    REQUIRE( guest.wear_item( item( itype_id( "debug_backpack" ) ), false ) );
    guest.set_wielded_item( item( itype_id( "glock_19" ) ) );
    auto base = guest.get_wielded_item();
    auto mod = guest.i_add( item( itype_id( "rail_laser_sight" ) ) );
    REQUIRE( base );
    REQUIRE( mod );
    // This unit fixture calls the inventory session directly, without the
    // active admission server which assigns identities in a live room.
    base->realtime_item_id = 84833;
    mod->realtime_item_id = 84834;
    host.set_wielded_item( item( itype_id( "glock_19" ) ) );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    const auto send = [&]( const std::string &request ) {
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, request ) ) );
        return reply;
    };
    auto menu = send( "open" );
    const auto src = std::find( server.items.begin(), server.items.end(), mod );
    const auto dst = std::find( server.items.begin(), server.items.end(), base );
    REQUIRE( src != server.items.end() );
    REQUIRE( dst != server.items.end() );
    const int from = std::distance( server.items.begin(), src );
    const int to = std::distance( server.items.begin(), dst );
    REQUIRE( menu.details[from].id == mod->realtime_item_id );
    REQUIRE( menu.details[to].id == base->realtime_item_id );
    REQUIRE_FALSE( menu.details[to].gun_slots.empty() );
    REQUIRE( menu.details[to].gun_stats.valid );
    CHECK( menu.details[to].gun_stats.dispersion == base->gun_dispersion( true, false ) );
    CHECK( menu.details[to].gun_stats.sights == base->sight_dispersion( guest ).first );
    CHECK( std::any_of( menu.details[to].gun_slots.begin(), menu.details[to].gun_slots.end(),
    [&]( const auto &slot ) {
        return slot.first == mod->type->gunmod->location.str() && slot.second.empty();
    } ) );
    REQUIRE( menu.details[from].compatible_guns.size() == 1 );
    REQUIRE( menu.details[from].compatible_guns.front().first == to );
    REQUIRE_FALSE( menu.details[from].compatible_guns.front().second.permanent );
    menu.request( from, "gunmod", to, 0 );
    REQUIRE_FALSE( menu.pending.empty() );
    SECTION( "host starts the original work only for the guest" ) {
        const auto response = send( menu.pending );
        CHECK( response.feedback.empty() );
        CHECK( guest.activity.id().str() == "ACT_GUNMOD_ADD" );
        CHECK_FALSE( host.activity );
        CHECK( host.get_wielded_item()->gunmods().empty() );
        CHECK_FALSE( send( menu.pending ).feedback.empty() );
    }
    SECTION( "a forged identity or an item no longer carried is harmless" ) {
        auto request = menu.pending;
        const auto named = request.find( "\"device\":" );
        REQUIRE( named != std::string::npos );
        const auto number = named + std::string( "\"device\":" ).size();
        const auto last = request.find_first_not_of( "0123456789", number );
        request.replace( number, last - number, "0" );
        CHECK_FALSE( send( request ).feedback.empty() );
        CHECK_FALSE( guest.activity );
        auto lost = guest.i_rem( &*mod );
        CHECK_FALSE( send( menu.pending ).feedback.empty() );
        CHECK_FALSE( guest.activity );
        CHECK( base->gunmods().empty() );
        CHECK( host.get_wielded_item()->gunmods().empty() );
    }
}

TEST_CASE( "guest_inventory_returns_full_native_item_details", "[fp3d][mp_inspect]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    avatar &host = get_avatar();
    avatar guest;
    clear_character( guest );
    map &here = get_map();
    guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    inventory_session server;
    const auto inspect = [&]() {
        inventory_snapshot menu;
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.size() == 1 );
        menu.request( 0, "inspect" );
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, menu.pending ) ) );
        REQUIRE( reply.feedback.empty() );
        REQUIRE_FALSE( reply.description.empty() );
        return reply.description;
    };

    SECTION( "long UTF-8 inscriptions can be read both ways without truncating or mixing revisions" ) {
        std::string note = "begin\n";
        for( int i = 0; i < 34000; ++i ) {
            note += "访客甲";
        }
        note += "\nend";
        guest.set_wielded_item( item( itype_id( "rock" ) ) );
        guest.get_wielded_item()->set_var( "item_note", note );
        // Recipe knowledge at the end of info() is specific to the reader.
        const auto expected = remove_color_tags( preview_item_info( *guest.get_wielded_item(), guest ) );
        REQUIRE( expected.size() > 262144 );
        const auto send = [&]( const std::string &request ) {
            server.next_request = {};
            inventory_snapshot reply;
            REQUIRE( reply.read( server.handle( guest, here, request ) ) );
            return reply;
        };
        auto menu = send( "open" );
        menu.request( 0, "inspect" );
        auto page = send( menu.pending );
        REQUIRE( page.description_pages > 2 );
        CHECK( page.description_page == 0 );
        page.turn_description( false );
        CHECK( page.pending.empty() );
        std::string whole = page.description;
        const int pages = page.description_pages;
        const auto first = page.description;
        guest.get_wielded_item()->set_var( "item_note", "changed after opening" );
        for( int i = 1; i < pages; ++i ) {
            page.turn_description( true );
            REQUIRE_FALSE( page.pending.empty() );
            page = send( page.pending );
            REQUIRE( page.description_page == i );
            REQUIRE( page.description_pages == pages );
            REQUIRE_FALSE( page.description.empty() );
            CHECK( ( static_cast<unsigned char>( page.description.front() ) & 0xc0 ) != 0x80 );
            whole += page.description;
        }
        CHECK( whole.size() == expected.size() );
        CHECK( whole.find( note ) != std::string::npos );
        CHECK( whole.compare( expected ) == 0 );
        page.turn_description( true );
        CHECK( page.pending.empty() );
        for( int i = pages - 2; i >= 0; --i ) {
            page.turn_description( false );
            page = send( page.pending );
            REQUIRE( page.description_page == i );
        }
        CHECK( page.description == first );
        page.turn_description( true );
        guest.remove_weapon();
        const auto removed = send( page.pending );
        CHECK( removed.description.empty() );
        CHECK_FALSE( removed.feedback.empty() );
        CHECK_FALSE( server.inspection );
    }
    SECTION( "read-only inspection does not interrupt work or enable a mutation" ) {
        guest.set_wielded_item( item( itype_id( "rock" ) ) );
        guest.assign_activity( activity_id( "ACT_WAIT" ), 1000 );
        const auto moves = guest.activity.moves_left;
        CHECK_FALSE( inspect().empty() );
        CHECK( guest.activity.moves_left == moves );
        REQUIRE( guest.activity.id() == activity_id( "ACT_WAIT" ) );
        guest.cancel_activity();
    }
    SECTION( "worn duffel bag includes the same pockets, protection and encumbrance" ) {
        const item bag( itype_id( "duffelbag" ) );
        REQUIRE( guest.wear_item( bag, false ) );
        const std::string details = inspect();
        // The native storage list puts worn items first. Match both outfits.
        const auto worn = host.wear_item( bag, false );
        REQUIRE( worn );
        CHECK( details == remove_color_tags( ( *worn )->info( true ) ) );
    }
    SECTION( "the host's identified books stay unknown to the guest" ) {
        const item book( itype_id( "manual_mechanics" ) );
        guest.set_wielded_item( book );
        const auto expected = remove_color_tags( guest.get_wielded_item()->info( true ) );
        host.identify( book );
        REQUIRE( expected != remove_color_tags( guest.get_wielded_item()->info( true ) ) );
        CHECK( inspect() == expected );
        CHECK_FALSE( guest.has_identified( book.typeId() ) );
    }
    SECTION( "combat details use the guest's skill and leave the local viewer unchanged" ) {
        const skill_id melee( "melee" );
        guest.set_skill_level( melee, 5 );
        guest.set_wielded_item( item( itype_id( "knife_huge" ) ) );
        const std::string details = inspect();
        CHECK( details != remove_color_tags( guest.get_wielded_item()->info( true ) ) );
        host.set_skill_level( melee, 5 );
        CHECK( details == remove_color_tags( guest.get_wielded_item()->info( true ) ) );
    }
    SECTION( "only an explicit inspection teaches the reader the named story" ) {
        const snippet_id id( "note_child_2" );
        const auto text = SNIPPET.get_snippet_by_id( id );
        REQUIRE( text );
        item note( itype_id( "paper" ) );
        note.set_snippet( id );
        guest.set_wielded_item( note );
        const auto before = host.get_snippets();
        CHECK_FALSE( preview_item_info( note, guest ).empty() );
        CHECK_FALSE( guest.has_seen_snippet( id ) );
        CHECK( inspect().find( text->translated() ) != std::string::npos );
        CHECK( host.get_snippets() == before );
        CHECK( guest.has_seen_snippet( id ) );
    }
    SECTION( "the first inspection of a blacksmith sketch unlocks only the guest's dialogue" ) {
        const snippet_id sketch( "artisan_prototypes_1" );
        const std::string key = "dialogue_artisans_seen_blacksmith_sketches";
        item note( itype_id( "paper" ) );
        note.set_snippet( sketch );
        guest.set_wielded_item( note );
        const auto before = host.get_snippets();
        REQUIRE_FALSE( host.maybe_get_value( key ) );
        REQUIRE_FALSE( guest.maybe_get_value( key ) );
        CHECK_FALSE( inspect().empty() );
        REQUIRE( guest.maybe_get_value( key ) );
        CHECK( guest.maybe_get_value( key )->str() == "yes" );
        REQUIRE( guest.has_seen_snippet( sketch ) );
        guest.remove_value( key );
        server.next_request = {};
        CHECK_FALSE( inspect().empty() );
        CHECK_FALSE( guest.maybe_get_value( key ) );
        CHECK_FALSE( host.maybe_get_value( key ) );
        CHECK( host.get_snippets() == before );
    }
}

TEST_CASE( "room_travel_accepts_teammate_survey_but_not_unknown_destinations",
           "[fp3d][guest_parity][mp_room_map]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73147 ) );
    guest.setpos( here, tripoint_bub_ms( 63, 63, 0 ) );
    const auto from = guest.pos_abs_omt();
    const auto destination = from + tripoint_rel_omt::east;
    const auto terrain = overmap_buffer.ter( destination );
    const auto sight = overmap_buffer.seen( destination );
    const auto cell = overmap_buffer.get_existing_om_global( destination );
    REQUIRE( cell.om );
    const on_out_of_scope reset( [&] {
        overmap_buffer.ter_set( destination, terrain );
        cell.om->set_seen( cell.local, sight, true );
    } );
    overmap_buffer.ter_set( destination, oter_str_id( "field" ).id() );
    cell.om->set_seen( cell.local, om_vision_level::unseen, true );
    here.build_map_cache( 0, true );
    std::set<tripoint_abs_omt> own{ from };
    bool dirty = false;
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0, false, { &own, &dirty, true } ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    CHECK_FALSE( sim.guest_overmap_walk( guest, destination ) );
    inventory_session teammate;
    teammate.join_survey( { destination } );
    CHECK( sim.guest_overmap_walk( guest, destination ) );
    CHECK_FALSE( own.count( destination ) );
    CHECK( sim.guest_overmap_walk( guest, std::nullopt ) );
}

TEST_CASE( "guest_color_edits_keep_other_mappings_and_can_restore_defaults", "[fp3d][guest_parity]" )
{
    const auto file = PATH_INFO::user_dir_path() / ( "qa-colors-" + fp3d_identity::uuid() + ".json" );
    const on_out_of_scope cleanup( [&] {
        std::error_code ec;
        std::filesystem::remove( file.get_unrelative_path(), ec );
    } );
    color_manager palette;
    palette.load_default();
    fp3d_ui::color_overrides choices;
    choices["c_red"] = { "c_blue", "c_yellow" };
    choices["c_green"] = { "", "c_red" };
    REQUIRE( fp3d_ui::save_colors( palette, file, choices ) );
    CHECK( palette.get( def_c_red ) == palette.get( def_c_blue ) );
    auto restored = fp3d_ui::read_colors( palette );
    CHECK( restored == choices );
    fp3d_ui::color_overrides preset;
    CHECK( fp3d_ui::load_color_template( palette, file, preset ) );
    CHECK( preset == choices );
    REQUIRE( fp3d_ui::load_color_template( palette, PATH_INFO::color_templates() / "no_bright_background.json",
                                          preset ) );
    CHECK_FALSE( preset.empty() );
    CHECK( fp3d_ui::load_color_template( palette, PATH_INFO::color_templates() / "default.json", preset ) );
    CHECK( preset.empty() );
    CHECK( fp3d_ui::read_colors( palette ) == choices );
    restored["c_red"] = { "", "" };
    REQUIRE( fp3d_ui::save_colors( palette, file, restored ) );
    CHECK( palette.get( def_c_red ) != palette.get( def_c_blue ) );
    choices.erase( "c_red" );
    CHECK( fp3d_ui::read_colors( palette ) == choices );
    restored["c_green"].second = "unknown";
    CHECK_FALSE( fp3d_ui::save_colors( palette, file, restored ) );
    CHECK( fp3d_ui::read_colors( palette ) == choices );
}

// With CDDA_GUEST_SETTINGS_PHASE=write and then read, the two phases can also
// run in separate processes against one disposable --user-dir.
TEST_CASE( "guest_settings_survive_reopening_character_and_local_palette_files",
           "[mp_settings_files][guest_parity]" )
{
    using namespace fp3d_multiplayer;
    const char *phase_env = std::getenv( "CDDA_GUEST_SETTINGS_PHASE" );
    const std::string phase = phase_env ? phase_env : "";
    REQUIRE( ( phase.empty() || phase == "write" || phase == "read" ) );
    const std::string world = phase.empty() ? fp3d_identity::uuid() : "fc58726c-4102-4368-b143-319a17467fd7";
    const auto dir = PATH_INFO::user_dir_path() / ( "qa-personal-settings-" + world );
    const auto folder = dir.get_unrelative_path();
    const auto file = dir / "custom_colors.json";
    const std::string owner = "test:settings";
    const fp3d_ui::color_overrides colors = { { "c_green", { "c_red", "c_blue" } } };
    clear_map();
    clear_avatar();
    clear_npcs();
    auto &host = get_avatar();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    bool created = false;
    const on_out_of_scope cleanup( [&] {
        tracker.set_continuous_projection( previous );
        if( phase.empty() && created ) {
            std::error_code ec;
            std::filesystem::remove_all( folder, ec );
        }
    } );
    if( phase != "read" ) {
        created = std::filesystem::create_directory( folder );
        REQUIRE( created );
        avatar guest;
        clear_character( guest );
        guest.setID( character_id( 75381 ) );
        guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
        guest.name = "Settings test";
        inventory_session server;
        inventory_snapshot menu;
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        const auto save = [&]() {
            REQUIRE_FALSE( menu.pending.empty() );
            server.next_request = {};
            inventory_snapshot next;
            REQUIRE( next.read( server.handle( guest, here, menu.pending ) ) );
            REQUIRE( next.feedback.empty() );
            menu = std::move( next );
        };
        menu.pickup_weight = 37;
        menu.pickup_volume = 41;
        menu.pickup_setting( 20 );
        save();
        menu.pickup_draft = "app*";
        menu.pickup_setting( 16 );
        save();
        menu.pickup_draft = "apple";
        menu.pickup_setting( 17 );
        save();
        menu.pickup_setting( 33, -1 );
        save();
        menu.set_note_rule( "@stairs", 1 );
        save();
        menu.set_note_rule( "", 1 );
        save();
        REQUIRE( guest.prof );
        character_record record;
        record.world = world;
        record.native_id = guest.getID().get_value();
        record.owner = owner;
        record.name = guest.name;
        record.profession = guest.prof->ident().str();
        REQUIRE( store_character( dir, record, &guest, scenario::generic()->ident().str() ) );
        color_manager palette;
        palette.load_default();
        REQUIRE( fp3d_ui::save_colors( palette, file, colors ) );
    }
    if( phase != "write" ) {
        REQUIRE( guest_characters( dir, world, "test:other" ).empty() );
        const auto saved = guest_characters( dir, world, owner );
        REQUIRE( saved.size() == 1 );
        avatar loaded;
        std::string sc;
        REQUIRE( restore_guest( dir, saved.front(), loaded, sc ) );
        REQUIRE( loaded.getID() == character_id( 75381 ) );
        inventory_session session;
        inventory_snapshot reopened;
        REQUIRE( reopened.read( session.handle( loaded, here, "open" ) ) );
        CHECK( reopened.pickup_weight == 37 );
        CHECK( reopened.pickup_volume == 41 );
        CHECK( reopened.pickup_patterns == std::vector<std::string>{ "-apple", "+app*" } );
        CHECK( reopened.auto_notes );
        CHECK( reopened.stair_notes );
        color_manager palette;
        palette.load_default();
        palette.load_custom( file );
        CHECK( fp3d_ui::read_colors( palette ) == colors );
        CHECK( palette.get( def_c_green ) == palette.get( def_c_red ) );
    }
    CHECK_FALSE( host.maybe_get_value( "mp_pickup_patterns" ) );
    CHECK_FALSE( host.maybe_get_value( "fp3d_auto_stairs" ) );
    CHECK_FALSE( host.maybe_get_value( "fp3d_auto_extras" ) );
}

TEST_CASE( "guest_can_choose_a_repair_tool_and_garment_across_inventory_pages",
           "[mp_repair_pages][mp_repair]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    map &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms origin( 65, 65, 0 );
    host.setpos( here, origin + tripoint::west );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 75374 ) );
    guest.setpos( here, origin );
    guest.set_skill_level( skill_id( "tailor" ), 10 );
    guest.recalc_sight_limits();
    item bag( itype_id( "debug_backpack" ) );
    for( int i = 0; i < 35; ++i ) {
        item gloves( itype_id( "gloves_leather" ) );
        gloves.set_damage( 3000 );
        gloves.set_var( "item_label", "Gloves" + std::to_string( i ) );
        bag.force_insert_item( gloves, pocket_type::CONTAINER );
    }
    REQUIRE( guest.wear_item( bag, false ) );
    auto thread = here.add_item_or_charges_ret_loc( origin, item( itype_id( "thread" ), calendar::turn, 400 ) );
    guest.set_wielded_item( item( itype_id( "tailors_kit" ) ) );
    auto held = guest.get_wielded_item();
    REQUIRE( held->reload( guest, thread, 400 ) );
    const int charges = held->ammo_remaining();
    std::uint64_t serial = 121001;
    for( auto loc : guest.all_items_loc() ) {
        loc->realtime_item_id = serial++;
    }
    for( int i = 0; i < 10; ++i ) {
        here.add_item( origin, item( itype_id( "leather" ) ) ).realtime_item_id = serial++;
    }
    for( int i = 0; i < 2050; ++i ) {
        item stone( itype_id( "rock" ) );
        stone.set_var( "item_note", std::to_string( i ) );
        here.add_item( origin + point( i % 3 - 1, ( i / 3 ) % 3 - 1 ), stone ).realtime_item_id = serial++;
    }
    auto second = here.add_item_or_charges_ret_loc( origin + tripoint_rel_ms( 1, 1, 0 ), item( *held ) );
    REQUIRE( second );
    second->realtime_item_id = serial++;
    second->set_var( "item_label", "Other kit" );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot menu;
    REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
    const auto submit = [&]() {
        REQUIRE_FALSE( menu.pending.empty() );
        server.next_request = {};
        inventory_snapshot next;
        REQUIRE( next.read( server.handle( guest, here, menu.pending ) ) );
        menu = std::move( next );
    };
    REQUIRE( menu.more_items );
    const auto locate = [&]( std::uint64_t key ) {
        const auto found = std::find_if( menu.details.begin(), menu.details.end(), [&]( const auto &entry ) {
            return entry.id == key;
        } );
        return static_cast<size_t>( found - menu.details.begin() );
    };
    REQUIRE( locate( second->realtime_item_id ) == menu.details.size() );
    const auto glove = std::find_if( menu.details.begin(), menu.details.end(), []( const auto &entry ) {
        return entry.sprite == "gloves_leather";
    } );
    REQUIRE( glove != menu.details.end() );
    const auto garment_id = glove->id;
    menu.request( locate( garment_id ), "repair_tools" );
    submit();
    REQUIRE( menu.repair_picker );
    CHECK_FALSE( menu.repair_picker->from_tool );
    REQUIRE( menu.repair_picker->rows.size() >= 2 );
    const auto &tools = menu.repair_picker->rows;
    const auto other = std::find_if( tools.begin(), tools.end(), [&]( const auto &row ) {
        return row.kit == second->realtime_item_id && row.target == garment_id;
    } );
    REQUIRE( other != tools.end() );
    REQUIRE( other->repeat );
    REQUIRE( other->materials );
    const int row = static_cast<int>( other - tools.begin() );
    menu.request( locate( garment_id ), "repair_repeat", row );
    REQUIRE_FALSE( menu.pending.empty() );
    const auto pos = menu.pending.find( std::to_string( second->realtime_item_id ) );
    REQUIRE( pos != std::string::npos );
    menu.pending.replace( pos, std::to_string( second->realtime_item_id ).size(),
                          std::to_string( held->realtime_item_id ) );
    submit();
    CHECK_FALSE( guest.activity );
    CHECK( held->ammo_remaining() == charges );
    menu.turn_page( true, {} );
    submit();
    const auto tool = locate( second->realtime_item_id );
    REQUIRE( tool < menu.details.size() );
    REQUIRE( locate( garment_id ) == menu.details.size() );
    menu.request( tool, "use_options" );
    submit();
    REQUIRE( menu.repair_picker );
    REQUIRE( menu.repair_picker->from_tool );
    REQUIRE( menu.repair_picker->more );
    REQUIRE( menu.use_index );
    REQUIRE( std::any_of( menu.use_choices.begin(), menu.use_choices.end(), []( const auto &entry ) {
        return entry.method == "repair" && entry.enabled;
    } ) );
    menu.request( *menu.use_index, "repair_page", 1 );
    submit();
    REQUIRE( menu.repair_picker );
    REQUIRE( menu.repair_picker->page == 1 );
    REQUIRE_FALSE( menu.repair_picker->rows.empty() );
    const auto pick = menu.repair_picker->rows.back();
    REQUIRE( pick.repeat );
    REQUIRE( pick.materials );
    REQUIRE( menu.use_index );
    menu.request( *menu.use_index, "repair_repeat", menu.repair_picker->rows.size() - 1 );
    submit();
    REQUIRE( guest.activity.id() == activity_id( "ACT_REPAIR_ITEM" ) );
    REQUIRE( guest.activity.targets.size() == 2 );
    REQUIRE( guest.activity.targets.front() == second );
    CHECK( guest.activity.targets.back()->realtime_item_id == pick.target );
    CHECK( guest.activity.get_str_value( 2 ) == "repeat_mending" );
    REQUIRE( guest.activity.coords.size() == 1 );
    CHECK( guest.activity.coords.front() == second.pos_abs() );
    CHECK( held->ammo_remaining() == charges );
    CHECK_FALSE( host.activity );
    guest.cancel_activity();
}

TEST_CASE( "guest_water_extraction_binds_source_and_all_selected_vessels",
           "[mp_extract][mp_bionic_target]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    const auto power = host.get_power_level();
    const auto host_moves = host.get_moves();
    const bionic_id extractor( "bio_water_extractor" );
    const tripoint_bub_ms origin( 65, 65, 0 );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 75372 ) );
    guest.setpos( here, origin );
    guest.add_bionic( bionic_id( "bio_power_storage" ) );
    guest.add_bionic( extractor );
    guest.set_power_level( guest.get_max_power_level() );
    guest.recalc_sight_limits();
    bionic &bio = guest.bionic_at_index( guest.num_bionics() - 1 );
    REQUIRE( bio.id == extractor );
    REQUIRE( guest.enough_power_for( extractor ) );
    const auto initial = guest.get_power_level();
    item pack( itype_id( "debug_backpack" ) );
    for( int i = 0; i < 25; ++i ) {
        item bottle( itype_id( "bottle_plastic" ) );
        bottle.set_var( "item_label", "Bottle" + std::to_string( i ) );
        pack.force_insert_item( bottle, pocket_type::CONTAINER );
    }
    REQUIRE( guest.wear_item( pack, false ) );
    std::uint64_t id = 31000;
    for( auto loc : guest.all_items_loc() ) {
        loc->realtime_item_id = id++;
    }
    auto body = item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn );
    body.set_item_temperature( units::from_celsius( 22 ) );
    body.set_var( "remaining_water", 5 );
    auto corpse = here.add_item_or_charges_ret_loc( origin, body );
    REQUIRE( corpse );
    corpse->realtime_item_id = id++;
    auto nearby = here.add_item_or_charges_ret_loc( origin + tripoint_rel_ms::east,
                  item( itype_id( "bottle_plastic" ) ) );
    REQUIRE( nearby );
    nearby->realtime_item_id = id++;
    nearby->set_var( "item_label", "East vessel" );
    auto *car = here.add_vehicle( vproto_id( "none" ), origin + tripoint_rel_ms::west, 0_degrees, 0, 0, false );
    REQUIRE( car );
    const on_out_of_scope cleanup( [&] { here.destroy_vehicle( car ); } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int tank = car->install_part( here, point_rel_ms::zero, vpart_id( "tank_test" ) );
    REQUIRE( tank >= 0 );
    car->is_locked = false;
    const auto keg = origin + tripoint_rel_ms::north;
    const auto ground = origin + tripoint_rel_ms::south;
    here.furn_set( keg, furn_str_id( "f_wood_keg" ) );
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    CHECK_FALSE( guest.activate_bionic( bio ) );
    inventory_session server;
    inventory_snapshot menu;
    REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
    const auto send = [&]( const std::string &verb, int value ) {
        server.next_request = {};
        menu.ability( verb, extractor.str(), bio.get_uid(), value );
        const auto request = menu.pending;
        REQUIRE_FALSE( request.empty() );
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, request ) ) );
        menu = std::move( reply );
        return request;
    };
    send( "bionic_targets", 0 );
    REQUIRE( menu.extraction );
    REQUIRE( menu.target_sites.size() == 1 );
    send( "bionic_target", 0 );
    REQUIRE( menu.extraction );
    CHECK( menu.extraction->available == 5 );
    REQUIRE( menu.extraction->more );
    REQUIRE( menu.target_sites.size() == 24 );
    // The debug pack is also watertight. Select a bottle by its displayed label.
    const auto choose = [&]( const std::string &label ) {
        const auto entry = std::find_if( menu.target_sites.begin(), menu.target_sites.end(),
        [&]( const auto &name ) {
            return name.find( "[ ] " + label ) == 0 || name.find( "[x] " + label ) == 0;
        } );
        CAPTURE( menu.target_sites );
        REQUIRE( entry != menu.target_sites.end() );
        REQUIRE( entry->find( " · 2 " ) != std::string::npos );
        send( "bionic_target", static_cast<int>( entry - menu.target_sites.begin() ) );
    };
    const auto first_page = menu.target_sites;
    CAPTURE( first_page );
    choose( "Bottle" );
    REQUIRE( menu.extraction );
    REQUIRE( menu.extraction->selected == 1 );
    send( "bionic_water_page", 1 );
    REQUIRE( menu.extraction );
    REQUIRE( menu.target_sites.size() > 3 );
    CHECK( menu.extraction->selected == 1 );
    choose( "East vessel" );
    REQUIRE( menu.extraction );
    REQUIRE( menu.extraction->selected == 2 );
    const auto count_water = [&]() {
        int count = 0;
        for( auto loc : guest.all_items_loc() ) {
            if( loc->typeId() == itype_id( "water_clean" ) ) {
                count += loc->charges;
            }
        }
        return count;
    };
    const int before = guest.get_moves();
    const auto choose_site = [&]( const std::string &label ) {
        CAPTURE( menu.target_sites, label );
        const auto found = std::find_if( menu.target_sites.begin(), menu.target_sites.end(),
        [&]( const auto &row ) { return row.find( label ) != std::string::npos; } );
        REQUIRE( found != menu.target_sites.end() );
        send( "bionic_target", static_cast<int>( found - menu.target_sites.begin() ) );
        REQUIRE( menu.extraction );
        REQUIRE( menu.extraction->selected == 3 );
    };
    SECTION( "the mounted tank receives only the remainder after both bottles" ) {
        choose_site( "Vehicle tank" );
        SECTION( "an unlocked stationary tank is charged the native refill cost" ) {
            const auto request = send( "bionic_fill", 0 );
            CHECK( count_water() == 2 );
            CHECK( car->part( tank ).ammo_remaining() == 1 );
            CHECK( car->part( tank ).ammo_current() == itype_id( "water_clean" ) );
            CHECK( corpse->get_var( "remaining_water", -1 ) == 0 );
            CHECK( guest.get_power_level() == initial - extractor->power_activate );
            CHECK( guest.get_moves() == before - 1200 );
            server.next_request = {};
            server.handle( guest, here, request );
            CHECK( car->part( tank ).ammo_remaining() == 1 );
            CHECK( guest.get_power_level() == initial - extractor->power_activate );
        }
        SECTION( "locking the vehicle invalidates the entire selection" ) {
            car->is_locked = true;
            send( "bionic_fill", 0 );
            CHECK( count_water() == 0 );
            CHECK( car->part( tank ).ammo_remaining() == 0 );
            CHECK( guest.get_power_level() == initial );
            CHECK( guest.get_moves() == before );
        }
        SECTION( "a changed tank level invalidates the offer even with room left" ) {
            REQUIRE( car->part( tank ).ammo_set( itype_id( "water_clean" ), 1 ) == 1 );
            send( "bionic_fill", 0 );
            CHECK( count_water() == 0 );
            CHECK( guest.get_power_level() == initial );
            CHECK( corpse->get_var( "remaining_water", -1 ) == 5 );
        }
    }
    SECTION( "a fixed keg or a chosen ground tile receives the remaining charge" ) {
        const bool use_keg = GENERATE( true, false );
        const auto tile = use_keg ? keg : ground;
        choose_site( use_keg ? "Keg" : "Pour on ground · 5 (+0,+1)" );
        SECTION( "transfer to the chosen square" ) {
            send( "bionic_fill", 0 );
            auto stack = here.i_at( tile );
            REQUIRE( stack.size() == 1 );
            CHECK( stack.only_item().typeId() == itype_id( "water_clean" ) );
            CHECK( stack.only_item().charges == 1 );
            CHECK( count_water() == 2 );
            CHECK( guest.get_moves() == before - 300 );
            CHECK( guest.get_power_level() == initial - extractor->power_activate );
            CHECK( corpse->get_var( "remaining_water", -1 ) == 0 );
        }
        SECTION( "a replaced fixture invalidates all destinations before activation" ) {
            here.furn_set( tile, use_keg ? furn_str_id( "f_null" ) : furn_str_id( "f_wood_keg" ) );
            send( "bionic_fill", 0 );
            CHECK( count_water() == 0 );
            CHECK( here.i_at( tile ).empty() );
            CHECK( guest.get_moves() == before );
            CHECK( guest.get_power_level() == initial );
            CHECK( corpse->get_var( "remaining_water", -1 ) == 5 );
        }
    }
    SECTION( "two containers share one activation and a replay cannot extract twice" ) {
        const auto request = send( "bionic_fill", 0 );
        CHECK_FALSE( menu.extraction );
        CHECK( count_water() == 2 );
        REQUIRE( nearby->all_items_top().size() == 1 );
        CHECK( nearby->all_items_top().front()->charges == 2 );
        CHECK( corpse->get_var( "remaining_water", 0 ) == 1 );
        CHECK( guest.get_power_level() == initial - extractor->power_activate );
        CHECK( guest.get_moves() == before - 200 );
        server.next_request = {};
        server.handle( guest, here, request );
        CHECK( guest.get_power_level() == initial - extractor->power_activate );
        CHECK( corpse->get_var( "remaining_water", 0 ) == 1 );
    }
    SECTION( "a full second container rejects the entire stale selection" ) {
        item water( itype_id( "water_clean" ), calendar::turn, 2 );
        water.set_item_temperature( units::from_celsius( 22 ) );
        REQUIRE( nearby->put_in( water, pocket_type::CONTAINER ).success() );
        send( "bionic_fill", 0 );
        CHECK( count_water() == 0 );
        CHECK( corpse->get_var( "remaining_water", 0 ) == 5 );
        CHECK( guest.get_power_level() == initial );
        CHECK( guest.get_moves() == before );
    }
    SECTION( "remaining water changed" ) {
        corpse->set_var( "remaining_water", 3 );
        send( "bionic_fill", 0 );
        CHECK( count_water() == 0 );
        CHECK( corpse->get_var( "remaining_water", 0 ) == 3 );
        CHECK( guest.get_power_level() == initial );
    }
    SECTION( "removed and replaced corpse" ) {
        corpse.remove_item();
        auto other = here.add_item_or_charges_ret_loc( origin, body );
        REQUIRE( other );
        other->realtime_item_id = id++;
        send( "bionic_fill", 0 );
        CHECK( count_water() == 0 );
        CHECK( other->get_var( "remaining_water", 0 ) == 5 );
        CHECK( guest.get_power_level() == initial );
    }
    SECTION( "deselect and cancel" ) {
        choose( "East vessel" );
        REQUIRE( menu.extraction );
        CHECK( menu.extraction->selected == 1 );
        send( "bionic_water_page", -1 );
        REQUIRE( menu.extraction );
        CHECK( menu.extraction->page == 0 );
        send( "bionic_target", -1 );
        CHECK_FALSE( menu.extraction );
        CHECK( count_water() == 0 );
        CHECK( guest.get_power_level() == initial );
    }
    CHECK( host.get_power_level() == power );
    CHECK( host.get_moves() == host_moves );
}

TEST_CASE( "guest_implant_weapon_picker_binds_refreshes_to_actual_compatible_items",
           "[mp_weapon_pages][mp_health]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    const bionic_id blade( "bio_blade" );
    auto &flags = const_cast<item::FlagsSetType &>( blade->installable_weapon_flags );
    restore_on_out_of_scope restore_flags( flags );
    const flag_id compatible( "DURABLE_MELEE" );
    flags = { compatible };
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 75371 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.add_bionic( blade );
    bionic &socket = guest.bionic_at_index( guest.num_bionics() - 1 );
    socket.set_weapon( item() );
    const unsigned uid = socket.get_uid();
    item bag( itype_id( "debug_backpack" ) );
    for( int i = 0; i < 132; ++i ) {
        item part( itype_id( "rock" ) );
        part.set_flag( compatible );
        part.set_var( "mp_serial", std::to_string( i ) );
        bag.force_insert_item( part, pocket_type::CONTAINER );
    }
    REQUIRE( guest.wear_item( bag, false ) );
    std::uint64_t id = 8100000000000000000ULL;
    for( auto loc : guest.all_items_loc() ) {
        loc->realtime_item_id = id++;
    }
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot menu;
    REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
    REQUIRE_FALSE( menu.implants.empty() );
    REQUIRE( menu.implants.back().paged_weapons );
    CHECK( menu.implants.back().weapon_page == -1 );
    const auto send = [&]( const std::string &payload ) {
        server.next_request = {};
        inventory_snapshot next;
        REQUIRE( next.read( server.handle( guest, here, payload ) ) );
        menu = std::move( next );
        REQUIRE_FALSE( menu.implants.empty() );
        REQUIRE( menu.implants.back().uid == uid );
    };
    const auto page = [&]( int number ) {
        menu.ability( "bionic_weapons", blade.str(), uid, number );
        send( menu.pending );
        REQUIRE( menu.implants.back().weapon_page == number );
    };
    std::set<std::uint64_t> offered;
    for( int i = 0; i <= 4; ++i ) {
        page( i );
        const auto &row = menu.implants.back();
        CHECK( row.more_weapons == ( i < 4 ) );
        REQUIRE( row.candidates.size() == row.weapon_ids.size() );
        for( const auto key : row.weapon_ids ) {
            CHECK( offered.insert( key ).second );
        }
    }
    REQUIRE( offered.size() == 132 );
    page( 3 );
    page( 4 );
    REQUIRE( server.bionic_weapons );
    REQUIRE( server.bionic_weapons->rows.size() == 4 );
    const auto old = menu.implants.back().weapon_ids.front();
    menu.ability( "bionic_weapon", blade.str(), uid, 0 );
    const auto stale = menu.pending;
    server.bionic_weapons->rows.front().second.remove_item();
    std::string label;
    for( int i = 0; i < 192; ++i ) {
        label += "武";
    }
    server.bionic_weapons->rows[1].second->set_var( "item_label", label );
    REQUIRE( server.bionic_weapons->rows[1].second->tname().size() > 512 );
    REQUIRE( server.handle( host, here, "health:0" ).empty() );
    const auto update = server.handle( guest, here, "health:0" );
    REQUIRE( menu.read_health( update ) );
    REQUIRE( menu.implants.back().weapon_ids.size() == 3 );
    CHECK( menu.implants.back().weapon_ids.front() != old );
    CHECK( menu.implants.back().candidates.front().size() <= 512 );
    CHECK_FALSE( menu.read_health( update ) );
    send( stale );
    CHECK_FALSE( socket.has_weapon() );
    page( 0 );
    page( -1 );
    CHECK_FALSE( server.bionic_weapons );
    page( 0 );
    REQUIRE( server.bionic_weapons );
    REQUIRE_FALSE( server.bionic_weapons->rows.empty() );
    auto &selected = server.bionic_weapons->rows.front().second;
    const auto expected = selected->get_var( "mp_serial" );
    REQUIRE_FALSE( expected.empty() );
    menu.ability( "bionic_weapon", blade.str(), uid, 0 );
    const auto request = menu.pending;
    send( request );
    REQUIRE( socket.has_weapon() );
    CHECK( socket.get_weapon().get_var( "mp_serial" ) == expected );
    CHECK_FALSE( server.bionic_weapons );
    send( request );
    CHECK( socket.get_weapon().get_var( "mp_serial" ) == expected );
    CHECK( host.num_bionics() == 0 );
}

TEST_CASE( "guest_sidebar_uses_the_enabled_layout_and_the_observers_own_values",
           "[mp_sidebar][mp_health]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    const restore_on_out_of_scope time( calendar::turn );
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 75368 ) );
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    guest.set_wielded_item( item( itype_id( "hammer" ) ) );
    host.set_wielded_item( item( itype_id( "crowbar" ) ) );
    host.toggle_trait( trait_id( "GOODHEARING" ) );
    host.volume = 62;
    guest.volume = 17;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    fp3d_inventory::hotbar guest_bar;
    const fp3d_inventory::scoped_hotbar use_bar( guest_bar );
    auto &manager = panel_manager::get_manager();
    restore_on_out_of_scope saved_manager( manager );
    manager.init();
    auto &panels = manager.get_current_layout().panels();
    panels.clear();
    const auto add = [&]( const std::string &id, bool enabled ) {
        panels.emplace_back( id, to_translation( id ), 1, 50, enabled );
        REQUIRE( widget_id( id ).is_valid() );
        panels.back().set_widget( widget_id( id ) );
    };
    add( "test_clause_text", true );
    add( "pain_desc_label", false );
    add( "wielding_desc", true );
    panels.emplace_back( "Map", to_translation( "Map" ), 5, 50, true );
    character_profile local;
    local.capture_sidebar( host );
    REQUIRE( local.sidebar_rows.size() == 2 );
    REQUIRE( local.sidebar_rows.front().find( "good hearing" ) != std::string::npos );
    inventory_session server;
    const auto packet = server.handle( guest, here, "open" );
    inventory_snapshot menu;
    REQUIRE( menu.read( packet ) );
    REQUIRE( menu.profile.sidebar_rows.size() == 2 );
    CHECK( menu.profile.sidebar_name == local.sidebar_name );
    REQUIRE( menu.profile.widgets.count( "sound_num" ) );
    CHECK( menu.profile.widgets.at( "sound_num" ).find( "17" ) != std::string::npos );
    CHECK( menu.profile.widgets.count( "safe_mode_desc" ) );
    CHECK( menu.profile.widgets.count( "compass_E_danger_layout" ) );
    CHECK( menu.profile.sidebar_map );
    CHECK( menu.profile.sidebar_rows[0].find( "good hearing" ) == std::string::npos );
    CHECK( menu.profile.sidebar_rows[1].find( "hammer" ) != std::string::npos );
    CHECK( menu.profile.sidebar_rows[1].find( "crowbar" ) == std::string::npos );
    CHECK( local.sidebar_rows[1].find( "crowbar" ) != std::string::npos );
    guest.toggle_trait( trait_id( "GOODHEARING" ) );
    panels.back().toggle = false;
    std::swap( panels[0], panels[2] );
    const auto update = server.handle( guest, here, "health:0" );
    REQUIRE( menu.read_health( update ) );
    CHECK_FALSE( menu.profile.sidebar_map );
    REQUIRE( menu.profile.sidebar_rows.size() == 2 );
    CHECK( menu.profile.sidebar_rows[0].find( "hammer" ) != std::string::npos );
    CHECK( menu.profile.sidebar_rows[1] == local.sidebar_rows.front() );
    CHECK_FALSE( menu.read_health( update ) );
    SECTION( "only visible real creatures enter the guest compass and its cache is restored" ) {
        panels.clear();
        add( "compass_legend_text", true );
        auto &cache = guest.get_mon_visible();
        cache.unique_mons[7].emplace_back( &mtype_id( "mon_dog" ).obj(), 3 );
        auto &zombie = spawn_test_monster( "mon_zombie", guest.pos_bub( here ) + point::east );
        zombie.set_realtime_entity_id( 987654 );
        const auto legend = [&]() {
            character_profile profile;
            profile.capture_sidebar( guest );
            REQUIRE( cache.unique_mons[7].size() == 1 );
            CHECK( cache.unique_mons[7].front().second == 3 );
            CHECK( cache.unique_mons[2].empty() );
            return profile.sidebar_rows.empty() ? std::string() : profile.sidebar_rows.front();
        };
        const std::string visible = legend();
        server.next_health = {};
        REQUIRE( menu.read_health( server.handle( guest, here, "health:1" ) ) );
        const auto east = menu.profile.widgets.at( "compass_E_danger_layout" );
        CHECK( east.find( zombie.type->sym ) != std::string::npos );
        CHECK( visible.find( "zombie" ) != std::string::npos );
        CHECK( visible.find( "dog" ) == std::string::npos );
        zombie.set_realtime_entity_id( 0 );
        CHECK( legend().find( "zombie" ) == std::string::npos );
        zombie.set_realtime_entity_id( 987654 );
        mtype disguised = *zombie.type;
        restore_on_out_of_scope original( zombie.type );
        disguised.set_flag( mon_flag_COPY_AVATAR_LOOK );
        zombie.type = &disguised;
        CHECK( legend().find( "zombie" ) == std::string::npos );
        server.next_health = {};
        REQUIRE( menu.read_health( server.handle( guest, here, "health:2" ) ) );
        CHECK( menu.profile.widgets.at( "compass_E_danger_layout" ) != east );
    }
    SECTION( "sidebar slot names and portrait follow only newer character revisions" ) {
        const auto original = menu.portrait_layers;
        REQUIRE_FALSE( original.empty() );
        REQUIRE( menu.sidebar.slots.size() == 8 );
        const auto empty = menu.sidebar.slots[3];
        fp3d_inventory::assign_slot( 3, guest.get_wielded_item() );
        guest.male = !guest.male;
        server.next_health = {};
        const auto equipped = server.handle( guest, here, "health:1" );
        REQUIRE( menu.read_health( equipped ) );
        CHECK( menu.sidebar.slots[3].find( "hammer" ) != std::string::npos );
        CHECK( menu.sidebar.slots[3].find( "crowbar" ) == std::string::npos );
        CHECK( menu.portrait_layers != original );
        fp3d_inventory::clear_slots();
        guest.male = !guest.male;
        server.next_health = {};
        REQUIRE( menu.read_health( server.handle( guest, here, "health:2" ) ) );
        CHECK_FALSE( menu.read_health( equipped ) );
        CHECK( menu.sidebar.slots[3] == empty );
        CHECK( menu.portrait_layers == original );
    }
    SECTION( "map uses only permitted cells and never restores the host cache" ) {
        peer_view client;
        client.players.emplace_back();
        client.terrain.z = 0;
        client.terrain.night_vision = true;
        auto &floor = client.terrain.cells[{ 1, 0 }];
        floor.first = "t_floor";
        floor.light = lit_level::LOW;
        auto &fixture = client.terrain.cells[{ 2, 0 }];
        fixture.first = "t_floor";
        fixture.second = "f_workbench";
        auto &memory = client.terrain.cells[{ 3, 0 }];
        memory.first = "t_wall";
        memory.remembered = true;
        client.creature_time = std::chrono::steady_clock::now();
        auto &hidden = client.creatures[1];
        hidden.x = 3;
        hidden.layers = { "mon_zombie" };
        auto &teammate = client.players.emplace_back();
        teammate.x = 2;
        teammate.map_color = c_magenta;
        client.players.emplace_back().x = 3; // Memory cannot reveal a player.
        auto &edge = client.terrain.cells[{ 42, 26 }];
        edge.first = "t_grass";
        auto &silhouette = client.creatures[3];
        silhouette.actor_only = true;
        silhouette.x = 5;
        silhouette.layers = { "mon_zombie" };
        auto &visible = client.creatures[2];
        visible.x = 42;
        visible.y = 26;
        visible.layers = { "mon_zombie" };
        visible.behavior = MATT_ATTACK;
        for( const auto start : { ACTION_AUTOPICKUP, ACTION_AUTONOTES, ACTION_COLOR, ACTION_ACTIONMENU } ) {
            peer_view opened;
            opened.inventory_deadline = std::chrono::steady_clock::now() + 2s;
            opened.room_mods = { mod_id( "dda" ), mod_id( "test_data" ) };
            opened.inventory_start_page = 7;
            opened.inventory_start_action = start;
            opened.receive_inventory( packet );
            REQUIRE( opened.inventory );
            CHECK( opened.inventory->page == 7 );
            CHECK( opened.inventory->room_mods == opened.room_mods );
            CHECK( opened.inventory->more_section == ( start == ACTION_ACTIONMENU ? 6 : 3 ) );
            CHECK( opened.inventory->focus_setting == ( start == ACTION_ACTIONMENU ? ACTION_NULL : start ) );
            CHECK( opened.inventory_start_action == ACTION_NULL );
            CHECK( opened.inventory->pending.empty() );
        }
        client.inventory_deadline = std::chrono::steady_clock::now() + 2s;
        client.receive_inventory( packet );
        REQUIRE( client.inventory );
        const auto &view = *client.inventory;
        const auto &frame = view.minimap;
        CHECK( frame.night_vision );
        REQUIRE( frame.actors.size() == 3 );
        CHECK( frame.actors[1].offset == point( 2, 0 ) );
        CHECK( frame.actors[1].color == c_magenta );
        CHECK( frame.actors.front().offset == point::zero );
        CHECK_FALSE( frame.actors.front().hostile );
        CHECK( frame.actors.back().offset == point( 42, 26 ) );
        CHECK( frame.actors.back().hostile );
        REQUIRE( frame.tiles.size() == 4 );
        const auto cell = [&]( int x ) -> const observed_minimap::cell & {
            const auto found = std::find_if( frame.tiles.begin(), frame.tiles.end(), [x]( const auto &tile ) {
                return tile.offset.x == x;
            } );
            REQUIRE( found != frame.tiles.end() );
            return *found;
        };
        CHECK( cell( 1 ).low );
        CHECK( cell( 1 ).color == ter_str_id( "t_floor" )->color() );
        CHECK( cell( 2 ).color == furn_str_id( "f_workbench" )->color() );
        CHECK( cell( 3 ).remembered );
        CHECK( cell( 42 ).offset.y == 26 );
    }
}

TEST_CASE( "guest_resumes_disassembly_only_at_the_original_available_bench",
           "[mp_bench_project][mp_craft_choices]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest, rival;
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto tile = origin + point::east;
    const auto site = here.get_abs( tile );
    for( auto *worker : { &guest, &rival } ) {
        clear_character( *worker );
        worker->setID( character_id( worker == &guest ? 75363 : 75364 ) );
        worker->name = worker == &guest ? "Alice" : "Bob";
        worker->setpos( here, worker == &guest ? origin : tile + point::east );
        worker->recalc_sight_limits();
        REQUIRE( worker->wear_item( item( itype_id( "debug_backpack" ) ), false ) );
        REQUIRE( worker->i_add( item( itype_id( "test_multitool" ) ) ) );
    }
    const bool cargo = GENERATE( false, true );
    CAPTURE( cargo );
    item source( itype_id( "test_rag_bundle" ) );
    item partial( &recipe_dictionary::get_uncraft( source.typeId() ), 1, source );
    partial.item_counter = 100000;
    partial.realtime_item_id = 98765;
    vehicle *car = nullptr;
    int bench = -1;
    const on_out_of_scope cleanup( [&] {
        if( car ) {
            here.destroy_vehicle( car );
        }
    } );
    if( cargo ) {
        car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
        REQUIRE( car );
        car->realtime_entity_id = 9166;
        for( int x = 0; x < 2; ++x ) {
            const point_rel_ms mount( x, 0 );
            REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
            bench = car->install_part( here, mount, vpart_id( x == 0 ? "seat" : "veh_table" ) );
            REQUIRE( bench >= 0 );
        }
        here.rebuild_vehicle_level_caches();
        REQUIRE( car->add_item( here, car->part( bench ), partial ) );
    } else {
        here.ter_set( tile, ter_str_id( "t_floor" ) );
        here.furn_set( tile, furn_str_id( "f_workbench" ) );
        here.add_item( tile, partial );
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    REQUIRE( sim.attach_guest( player_id{ 3 }, rival, 0 ) );
    const on_out_of_scope unboard( [&] {
        if( guest.in_vehicle ) {
            here.unboard_passenger( guest, guest.pos_bub( here ) );
        }
    } );
    if( cargo ) {
        here.board_vehicle( origin, &guest );
        REQUIRE( guest.in_vehicle );
    }
    const auto open = R"({"verb":"browse","workbench":true,"x":)" + std::to_string( site.x() ) +
                      R"(,"y":)" + std::to_string( site.y() ) + R"(,"z":0})";
    const auto offer = [&]( inventory_session &session, avatar &worker ) {
        inventory_snapshot menu;
        session.next_request = {};
        REQUIRE( menu.read( session.handle( worker, here, open ) ) );
        REQUIRE( menu.bench );
        REQUIRE( menu.bench->projects.size() == 1 );
        const size_t row = menu.bench->projects.front();
        REQUIRE( menu.details[row].sprite == "disassembly" );
        menu.request( row, "bench_resume" );
        REQUIRE_FALSE( menu.pending.empty() );
        return menu.pending;
    };
    inventory_session server, other;
    const auto attempt = offer( server, guest );
    const auto race = offer( other, rival );
    server.next_request = {};
    server.handle( guest, here, attempt );
    REQUIRE( guest.activity.id() == activity_id( "ACT_DISASSEMBLE" ) );
    auto job = dynamic_cast<const disassemble_activity_actor *>( guest.activity.get_actor() );
    REQUIRE( job );
    auto project = job->target;
    REQUIRE( project );
    CHECK( project->item_counter == 100000 );
    other.next_request = {};
    other.handle( rival, here, race );
    CHECK_FALSE( rival.activity );
    CHECK_FALSE( host.activity );
    CHECK( project->get_var( "activity_var" ) == guest.name );
    if( cargo ) {
        SECTION( "same passenger and table in motion" ) {
            car->velocity = 500;
            car->precalc_mounts( 1, 0_degrees, car->pivot_anchor[0] );
            REQUIRE( here.displace_vehicle( *car, tripoint_rel_ms::south, true, {}, true ) );
            here.build_map_cache( 0, true );
            here.update_visibility_cache( 0 );
            REQUIRE( project.pos_abs() == site + tripoint_rel_ms::south );
            sim.step( 50ms, {} );
            REQUIRE( guest.activity );
            CHECK( project->item_counter > 100000 );
            guest.cancel_activity();
        }
        SECTION( "lock interrupts the original work" ) {
            car->is_locked = true;
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            REQUIRE( project );
            CHECK_FALSE( project->has_var( "activity_var" ) );
        }
    } else {
        SECTION( "fixture replaced after confirmation" ) {
            here.furn_set( tile, furn_str_id::NULL_ID() );
            here.furn_set( tile, furn_str_id( "f_workbench" ) );
            sim.step( 50ms, {} );
            CHECK_FALSE( guest.activity );
            REQUIRE( project );
            CHECK( project->item_counter == 100000 );
            CHECK_FALSE( project->has_var( "activity_var" ) );
        }
        SECTION( "cancel then hand over the same partial" ) {
            guest.cancel_activity();
            const auto takeover = offer( other, rival );
            other.next_request = {};
            other.handle( rival, here, takeover );
            REQUIRE( rival.activity.id() == activity_id( "ACT_DISASSEMBLE" ) );
            REQUIRE( project );
            CHECK( project->get_var( "activity_var" ) == rival.name );
            rival.cancel_activity();
        }
    }
}

TEST_CASE( "guest_liquid_destinations_remain_reachable_after_the_combined_preview_is_full",
           "[mp_more_actions][mp_liquid][mp_heat]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    restore_on_out_of_scope reset_weather( get_weather().forced_temperature );
    get_weather().forced_temperature = units::from_celsius( 22 );
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73620 ) );
    const tripoint_bub_ms origin( 65, 65, 0 );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    item bag( itype_id( "debug_backpack" ) );
    for( int i = 0; i < 144; ++i ) {
        item jug( itype_id( "jug_plastic" ) );
        jug.set_var( "item_note", std::to_string( i ) );
        if( i < 10 ) {
            item water( itype_id( "water_clean" ), calendar::turn, 4 );
            water.set_item_temperature( units::from_celsius( 22 ) );
            REQUIRE( jug.put_in( water, pocket_type::CONTAINER ).success() );
        }
        bag.force_insert_item( jug, pocket_type::CONTAINER );
    }
    REQUIRE( guest.wear_item( bag, false ) );
    // The isolated simulation has no admission server to allocate persistent item IDs.
    int id = 90000;
    for( auto loc : guest.all_items_loc() ) {
        loc->realtime_item_id = id++;
    }
    auto pot = here.add_item_or_charges_ret_loc( origin, item( itype_id( "pot" ) ) );
    auto cooker = here.add_item_or_charges_ret_loc( origin, item( itype_id( "charcoal_cooker" ) ) );
    REQUIRE( pot );
    REQUIRE( cooker );
    pot->realtime_item_id = id++;
    cooker->realtime_item_id = id++;
    cooker->ammo_set( itype_id( "charcoal" ), 200 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot preview;
    REQUIRE( preview.read( server.handle( guest, here, "open" ) ) );
    int index = -1;
    for( size_t i = 0; i < preview.details.size(); ++i ) {
        const auto &row = preview.details[i];
        if( row.sprite == "water_clean" && row.deferred_actions && row.heat_outputs.empty() ) {
            index = static_cast<int>( i );
        }
    }
    REQUIRE( index >= 0 );
    const auto water = server.items[index];
    const auto turn = [&]( inventory_snapshot &from, inventory_snapshot &to, int step ) {
        from.request( index, step ? "pour_page" : "action_page", step );
        REQUIRE_FALSE( from.pending.empty() );
        server.next_request = {};
        REQUIRE( to.read( server.handle( guest, here, from.pending ) ) );
        REQUIRE( to.reopen_actions == water->realtime_item_id );
        REQUIRE( server.items[index] == water );
    };
    inventory_snapshot first;
    turn( preview, first, 0 );
    const auto &row = first.details[index];
    REQUIRE( row.heat_outputs.size() >= 134 );
    REQUIRE( row.fill_targets.size() == 128 );
    REQUIRE( row.more_pours );
    std::set<int> unique;
    for( const auto &entry : row.fill_targets ) {
        REQUIRE( unique.insert( entry.second.target ).second );
    }
    inventory_snapshot last;
    turn( first, last, 1 );
    const auto &rest = last.details[index];
    REQUIRE( rest.pour_page == 1 );
    CHECK_FALSE( rest.more_pours );
    REQUIRE_FALSE( rest.fill_targets.empty() );
    for( const auto &entry : rest.fill_targets ) {
        REQUIRE( unique.insert( entry.second.target ).second );
    }
    CHECK( unique.size() >= 134 );
    SECTION( "return to previous page" ) {
        inventory_snapshot previous;
        turn( last, previous, -1 );
        CHECK( previous.details[index].pour_page == 0 );
        CHECK( previous.details[index].fill_targets.size() == 128 );
    }
    SECTION( "second page still binds the exact destination" ) {
        const int slot = static_cast<int>( rest.fill_targets.size() ) - 1;
        const int dest = rest.fill_targets[slot].second.target;
        REQUIRE( dest >= 0 );
        const bool removed = GENERATE( false, true );
        last.request( index, "pour", slot, 1 );
        REQUIRE_FALSE( last.pending.empty() );
        if( removed ) {
            server.items[dest].remove_item();
        }
        server.next_request = {};
        server.handle( guest, here, last.pending );
        CHECK_FALSE( host.activity );
        CHECK( static_cast<bool>( guest.activity ) == !removed );
        REQUIRE( water );
        CHECK( water->charges == 4 );
    }
}

TEST_CASE( "guest_expands_late_item_choices_without_retargeting_another_stack",
           "[mp_more_actions][mp_item]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73619 ) );
    const tripoint_bub_ms origin( 65, 65, 0 );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    const int mode = GENERATE( 0, 1, 2, 3 );
    CAPTURE( mode );
    const itype_id source( mode == 0 ? "medium_battery_cell" : mode == 1 ? "battery_ups" :
                           mode == 2 ? "test_spell_study_book" : "test_ebook_reader" );
    item bag( itype_id( "debug_backpack" ) );
    const int total = mode == 3 ? 1 : 46;
    for( int i = 0; i < total; ++i ) {
        item kit( source );
        kit.set_var( "item_note", std::to_string( i ) );
        if( mode == 0 ) {
            kit.ammo_set( kit.ammo_default(), 56 );
        }
        if( mode < 2 ) {
            item lamp( itype_id( "flashlight" ) );
            lamp.set_var( "item_note", std::to_string( i ) );
            bag.force_insert_item( lamp, pocket_type::CONTAINER );
        }
        if( mode == 3 ) {
            item battery( itype_id( "test_battery_disposable" ) );
            battery.ammo_set( battery.ammo_default(), 100 );
            REQUIRE( kit.put_in( battery, pocket_type::MAGAZINE_WELL ).success() );
            for( int n = 0; n < 34; ++n ) {
                item book( itype_id( "test_spell_study_book" ) );
                book.set_var( "item_note", std::to_string( n ) );
                kit.force_insert_item( book, pocket_type::E_FILE_STORAGE );
            }
            kit.set_browsed( true );
        }
        bag.force_insert_item( kit, pocket_type::CONTAINER );
    }
    REQUIRE( guest.wear_item( bag, false ) );
    int id = 89600;
    for( auto loc : guest.all_items_loc() ) {
        loc->realtime_item_id = id++;
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot preview;
    REQUIRE( preview.read( server.handle( guest, here, "open" ) ) );
    int src = -1;
    for( size_t i = 0; i < preview.details.size(); ++i ) {
        if( preview.details[i].sprite == source.str() && preview.details[i].deferred_actions ) {
            src = static_cast<int>( i );
        }
    }
    REQUIRE( src >= 0 );
    auto original = server.items[src];
    const auto target = original->realtime_item_id;
    const auto expand = [&]( inventory_snapshot &from, inventory_snapshot &to, int step ) {
        from.request( src, "action_page", step );
        REQUIRE_FALSE( from.pending.empty() );
        server.next_request = {};
        REQUIRE( to.read( server.handle( guest, here, from.pending ) ) );
        REQUIRE( to.reopen_actions == target );
        REQUIRE( server.items[src] == original );
        REQUIRE( to.details[src].id == target );
        CHECK_FALSE( to.details[src].deferred_actions );
    };
    inventory_snapshot full;
    if( mode == 2 && GENERATE( true, false ) ) {
        preview.request( src, "use_options" );
        server.next_request = {};
        REQUIRE( full.read( server.handle( guest, here, preview.pending ) ) );
        REQUIRE( full.use_index == src );
        REQUIRE( std::any_of( full.use_choices.begin(), full.use_choices.end(),
        []( const auto &choice ) { return choice.enabled && choice.method == "spell"; } ) );
    } else {
        expand( preview, full, 0 );
    }
    const auto &row = full.details[src];
    inventory_snapshot last;
    if( mode == 0 ) {
        REQUIRE( row.cell_targets.size() == 46 );
        full.request( src, "insert_cell", row.cell_targets.back() );
    } else if( mode == 1 ) {
        REQUIRE( row.compatible_tools.size() == 46 );
        full.request( src, "toolmod", row.compatible_tools.back().first );
    } else if( mode == 2 ) {
        REQUIRE( row.spells.size() == 2 );
        full.request( src, "spell", 0, 0 );
    } else {
        REQUIRE( row.spells.size() == 64 );
        REQUIRE( row.more_study );
        expand( full, last, 1 );
        REQUIRE( last.details[src].study_page == 1 );
        REQUIRE( last.details[src].spells.size() == 4 );
        CHECK_FALSE( last.details[src].more_study );
        if( GENERATE( false, true ) ) {
            inventory_snapshot back;
            expand( last, back, -1 );
            REQUIRE( back.details[src].spells.size() == 64 );
            CHECK( back.details[src].study_page == 0 );
            return;
        }
        last.request( src, "spell", 2, 0 );
    }
    const bool remove = GENERATE( false, true );
    if( remove ) {
        original.remove_item();
    }
    const auto &request = mode == 3 ? last.pending : full.pending;
    REQUIRE_FALSE( request.empty() );
    server.next_request = {};
    server.handle( guest, here, request );
    CHECK_FALSE( host.activity );
    if( remove ) {
        CHECK_FALSE( guest.activity );
    } else {
        CHECK( guest.activity.id().str() == ( mode == 0 ? "ACT_RELOAD" :
                mode == 1 ? "ACT_TOOLMOD_ADD" : "ACT_STUDY_SPELL" ) );
    }
}

TEST_CASE( "guest_heater_pages_preserve_the_selection_and_bind_the_last_cooker",
           "[mp_heater_pages][mp_heat]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73618 ) );
    const tripoint_bub_ms origin( 65, 65, 0 );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    std::vector<item_location> cookers;
    std::set<std::string> combinations;
    for( int i = 0; i < 12; ++i ) {
        auto pot = here.add_item_or_charges_ret_loc( origin, item( itype_id( "pot" ) ) );
        auto cooker = here.add_item_or_charges_ret_loc( origin, item( itype_id( "charcoal_cooker" ) ) );
        REQUIRE( pot );
        REQUIRE( cooker );
        pot->realtime_item_id = 89100 + i;
        cooker->realtime_item_id = 89200 + i;
        cooker->ammo_set( itype_id( "charcoal" ), 200 );
        cookers.push_back( cooker );
        for( int j = 0; j < 12; ++j ) {
            combinations.insert( std::to_string( 89100 + i ) + ":" + std::to_string( 89200 + j ) );
        }
    }
    for( int i = 0; i < 2; ++i ) {
        auto food = here.add_item_or_charges_ret_loc( origin, item( itype_id( "apple" ) ) );
        REQUIRE( food );
        food->realtime_item_id = 89300 + i;
        food->set_item_temperature( units::from_kelvin( 295 ) );
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( panel.heaters.size() == inventory_snapshot::heater_page_size );
    REQUIRE( panel.more_heaters );
    std::vector<size_t> foods;
    for( size_t i = 0; i < panel.details.size(); ++i ) {
        if( panel.details[i].sprite == "apple" ) {
            foods.push_back( i );
        }
    }
    REQUIRE( foods.size() == 2 );
    const auto *original = panel.details.data();
    const auto turn = [&]( int dir ) {
        panel.turn_heaters( dir );
        REQUIRE_FALSE( panel.pending.empty() );
        server.next_heaters = {};
        return server.handle( guest, here, std::exchange( panel.pending, {} ) );
    };
    for( const auto &row : panel.heaters ) {
        combinations.erase( row.key );
    }
    const auto first = panel.heaters.front().key;
    const auto second = turn( 1 );
    REQUIRE( panel.read_heaters( second ) );
    CHECK( panel.heater_page == 1 );
    CHECK_FALSE( panel.more_heaters );
    REQUIRE( panel.read_heaters( turn( -1 ) ) );
    CHECK( panel.heater_page == 0 );
    CHECK( panel.heaters.front().key == first );
    const auto again = turn( 1 );
    CHECK_FALSE( panel.read_heaters( second ) );
    REQUIRE( panel.read_heaters( again ) );
    CHECK( panel.details.data() == original );
    int slot = -1;
    for( size_t i = 0; i < panel.heaters.size(); ++i ) {
        if( combinations.erase( panel.heaters[i].key ) ) {
            slot = static_cast<int>( i );
        }
    }
    REQUIRE( combinations.empty() );
    REQUIRE( slot >= 0 );
    REQUIRE( panel.heat_cost( slot, foods ) > 0 );
    panel.request( foods.front(), "batch_heat", slot, -1, foods );
    REQUIRE_FALSE( panel.pending.empty() );
    const bool missing = GENERATE( false, true );
    if( missing ) {
        const auto &key = panel.heaters[slot].key;
        const auto target = std::find_if( cookers.begin(), cookers.end(), [&]( const auto &cooker ) {
            return key.substr( key.find( ':' ) + 1 ) == std::to_string( cooker->realtime_item_id );
        } );
        REQUIRE( target != cookers.end() );
        target->remove_item();
    }
    server.next_request = {};
    server.handle( guest, here, panel.pending );
    CHECK_FALSE( host.activity );
    if( missing ) {
        CHECK_FALSE( guest.activity );
    } else {
        REQUIRE( guest.activity.id() == activity_id( "ACT_HEATING" ) );
        CHECK( guest.activity.get_str_value( 0 ) == "realtime_batch_heat" );
    }
}

TEST_CASE( "guest_item_menus_keep_late_kits_bound_to_their_own_actions", "[mp_item][mp_many_kits]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 65, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73612 ) );
    const tripoint_bub_ms origin( 65, 65, 0 );
    guest.setpos( here, origin );
    guest.recalc_sight_limits();
    guest.set_skill_level( skill_id( "electronics" ), 3 );
    const int mode = GENERATE( 0, 1, 2, 3 );
    CAPTURE( mode );
    const itype_id type( mode == 0 ? "survivor_hairtrimmer" : mode == 1 ? "mp3" :
                         mode == 2 ? "tent_kit" : "bio_power_storage" );
    const int total = mode == 0 ? 19 : 67;
    item bag( itype_id( "debug_backpack" ) );
    const fault_id fault( "fault_electronic_blown_fuse" );
    for( int i = 0; i < total; ++i ) {
        item kit( type );
        kit.set_var( "item_note", std::to_string( i ) );
        if( mode == 1 ) {
            REQUIRE( kit.set_fault( fault, true, false ) );
        }
        bag.force_insert_item( kit, pocket_type::CONTAINER );
    }
    REQUIRE( guest.wear_item( bag, false ) );
    if( mode == 1 ) {
        here.add_item_or_charges( origin, item( itype_id( "screwdriver" ) ) );
        here.add_item_or_charges( origin, item( itype_id( "e_scrap" ) ) );
    } else if( mode == 3 ) {
        here.furn_set( origin, furn_str_id( "f_autodoc_couch" ) );
        here.furn_set( origin + point::east, furn_str_id( "f_autodoc" ) );
        item supply( itype_id( "anesthetic_kit" ) );
        supply.ammo_set( supply.ammo_default(), 1000 );
        auto kit = here.add_item_or_charges_ret_loc( origin, supply );
        REQUIRE( kit );
        kit->realtime_item_id = 89400;
    }
    // This simulation has no admission server to allocate the normal room item IDs.
    int id = 89401;
    for( auto loc : guest.all_items_loc() ) {
        loc->realtime_item_id = id++;
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    int count = 0;
    int target = -1;
    const void *shared = nullptr;
    for( size_t i = 0; i < panel.details.size(); ++i ) {
        const auto &row = panel.details[i];
        if( row.sprite != type.str() ) {
            continue;
        }
        if( mode == 3 ) {
            REQUIRE( row.implant_risk >= 0 );
            REQUIRE( row.implant_cost > 0 );
            target = static_cast<int>( i );
            ++count;
            continue;
        }
        const auto &choices = mode == 0 ? row.styles : mode == 1 ? row.fixes : row.tent_directions;
        REQUIRE_FALSE( choices.empty() );
        if( !count ) {
            shared = choices.labels.get();
        }
        CHECK( choices.labels.get() == shared );
        target = static_cast<int>( i );
        ++count;
    }
    REQUIRE( count == total );
    if( mode == 1 || mode == 2 ) {
        REQUIRE( panel.details[target].id != 0 );
        panel.request( target, "use_options" );
        server.next_request = {};
        inventory_snapshot options;
        REQUIRE( options.read( server.handle( guest, here, panel.pending ) ) );
        REQUIRE( options.use_index == target );
        REQUIRE( std::any_of( options.use_choices.begin(), options.use_choices.end(), [&]( const auto &choice ) {
            return choice.enabled && choice.method == ( mode == 1 ? "mend" : "pitch" );
        } ) );
        panel = std::move( options );
    }
    auto selected = server.items[target];
    REQUIRE( selected );
    const bool removed = GENERATE( false, true );
    CAPTURE( removed );
    panel.request( target, mode == 0 ? "groom" : mode == 1 ? "mend" :
                   mode == 2 ? "pitch" : "confirm_implant", mode == 2 ? 2 : 0 );
    REQUIRE_FALSE( panel.pending.empty() );
    if( removed ) {
        selected.remove_item();
    }
    server.next_request = {};
    REQUIRE_FALSE( server.handle( guest, here, panel.pending ).empty() );
    CHECK_FALSE( host.activity );
    if( removed ) {
        CHECK_FALSE( guest.activity );
    } else if( mode == 3 ) {
        CHECK( guest.activity.id() == activity_id( "ACT_OPERATION" ) );
        CHECK_FALSE( selected );
    } else {
        CHECK( guest.activity.id() == activity_id( mode == 0 ? "ACT_HAIRCUT" :
                mode == 1 ? "ACT_MEND_ITEM" : "ACT_TENT_PLACE" ) );
        REQUIRE_FALSE( guest.activity.targets.empty() );
        CHECK( guest.activity.targets.front() == selected );
    }
}

TEST_CASE( "guest_faction_contact_requires_the_saved_leader_and_a_live_channel",
           "[mp_records][mp_npc][mp_contact][mp_follower_trip]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 60, 60, 0 ) );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73591 ) );
    guest.name = "Scout";
    guest.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    guest.recalc_sight_limits();
    const int range = GENERATE( 1, 5, 31 );
    const bool radio = range == 31;
    CAPTURE( range );
    npc &person = spawn_npc( point_bub_ms( 65 + range, 65 ), "test_talker" );
    const auto id = person.getID();
    const on_out_of_scope cleanup( [&] {
        g->remove_npc_follower( id );
        clear_npcs();
    } );
    person.set_fac( faction_id( "your_followers" ) );
    person.set_attitude( NPCATT_FOLLOW );
    person.chatbin.talk_friend = "TALK_FRIEND";
    person.chatbin.talk_radio = "TALK_RADIO";
    person.chatbin.talk_friend_guard = "TALK_FRIEND_GUARD";
    person.set_skill_level( skill_id( "fabrication" ), 10 );
    g->add_npc_follower( id );
    item radio_set( itype_id( "two_way_radio" ) );
    item battery( itype_id( "light_battery_cell" ) );
    battery.ammo_set( itype_id( "battery" ), 10 );
    REQUIRE( radio_set.put_in( battery, pocket_type::MAGAZINE_WELL ).success() );
    person.set_wielded_item( radio_set );
    host.set_wielded_item( radio_set );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    inventory_session server;
    inventory_snapshot menu;
    REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
    CHECK( menu.records.followers.empty() );
    CHECK( menu.records.contacts.empty() );
    const auto poll = [&] {
        server.next_zones = {};
        return server.handle( guest, here, "zones:" + std::to_string( menu.revision ) + ":" +
                              std::to_string( menu.zone_revision ) );
    };
    person.set_value( "mp_follow_player", static_cast<double>( guest.getID().get_value() ) );
    REQUIRE( menu.read_zones( poll() ) );
    REQUIRE( menu.records.followers.size() == 1 );
    const auto &row = menu.records.followers.front();
    REQUIRE( row.first == id.get_value() );
    CHECK( row.second[0] == person.get_name() );
    CHECK( row.second[1].find( person.pos_abs_omt().to_string() ) != std::string::npos );
    CHECK( row.second[1].find( "10" ) != std::string::npos );
    if( radio ) {
        CHECK( menu.records.contacts.empty() );
        REQUIRE( guest.wield( radio_set ) );
        REQUIRE( menu.read_zones( poll() ) );
    }
    REQUIRE( menu.records.contacts.count( id.get_value() ) == 1 );
    auto call_time = 2s;
    const auto call = [&]( std::uint64_t step, const std::string &action, int option = -1 ) {
        server.next_request = {};
        return server.handle( guest, here, dialogue_request( menu.revision, step, action,
                              option, id.get_value() ), {}, call_time );
    };
    const auto choose = [&]( const std::string &wire, const std::string &text ) {
        CAPTURE( wire, text );
        REQUIRE( wire.find( "talk:{" ) == 0 );
        const auto response = json_loader::from_string( wire.substr( 5 ) ).get_object();
        response.allow_omitted_members();
        const auto rows = response.get_string_array( "lines" );
        const auto found = std::find_if( rows.begin(), rows.end(), [&]( const std::string &line ) {
            return line.find( text ) != std::string::npos;
        } );
        REQUIRE( found != rows.end() );
        return static_cast<int>( found - rows.begin() );
    };
    if( !radio ) {
        SECTION( "spoken orders let the same leader post and recall a guard" ) {
            const std::string suffix = GENERATE( "", "_Luo", "_Liam" );
            CAPTURE( suffix );
            person.chatbin.talk_friend = "TALK_FRIEND" + suffix;
            person.chatbin.talk_friend_guard = "TALK_FRIEND_GUARD" + suffix;
            const auto start = call( menu.zone_revision, "contact" );
            const auto orders = call( 1, "CONFIRM", choose( start, "something I want you to do" ) );
            const auto posted = call( 2, "CONFIRM", choose( orders, "Guard this position" ) );
            REQUIRE( person.is_guarding() );
            REQUIRE_FALSE( person.maybe_get_value( "mp_follow_player" ) );
            REQUIRE( person.maybe_get_value( "mp_guard_player" ) );
            CHECK( person.get_value( "mp_guard_player" ).dbl() == guest.getID().get_value() );
            const int recall = choose( posted, "come with me" );
            SECTION( "recall stays bound to the guest and a replay is inert" ) {
                const auto following = call( 3, "CONFIRM", recall );
                REQUIRE( following.find( "talk:{" ) == 0 );
                CHECK( person.is_following() );
                CHECK( npc_orders::leader( person ) == &guest );
                CHECK_FALSE( person.maybe_get_value( "mp_guard_player" ) );
                call( 3, "CONFIRM", recall );
                CHECK( npc_orders::leader( person ) == &guest );
            }
            SECTION( "the same order is available after reopening contact" ) {
                CHECK( call( 3, "QUIT" ).find( "talk:end:" ) == 0 );
                call_time += 2s;
                inventory_snapshot fresh;
                REQUIRE( fresh.read( server.handle( guest, here, "open", {}, call_time ) ) );
                menu = std::move( fresh );
                REQUIRE( menu.records.contacts.count( id.get_value() ) == 1 );
                const auto contact = call( menu.zone_revision, "contact" );
                CHECK( call( 1, "CONFIRM", choose( contact, "come with me" ) ).find( "talk:{" ) == 0 );
                CHECK( npc_orders::leader( person ) == &guest );
            }
            SECTION( "a camp assignment invalidates the offered recall" ) {
                person.assigned_camp = person.pos_abs_omt();
                CHECK( call( 3, "CONFIRM", recall ).find( "talk:end:" ) == 0 );
                CHECK( person.is_guarding() );
                CHECK( person.assigned_camp.has_value() );
            }
            SECTION( "an active companion mission cannot be cancelled by an old recall" ) {
                mission_id job;
                job.id = Camp_Collect_Firewood;
                person.set_companion_mission( person.pos_abs_omt(), "FACTION_CAMP", job );
                CHECK( call( 3, "CONFIRM", recall ).find( "talk:end:" ) == 0 );
                CHECK( person.has_companion_mission() );
                CHECK( person.is_guarding() );
                person.reset_companion_mission();
            }
            SECTION( "a reassigned guard cannot be recalled through the old contact" ) {
                person.set_value( "mp_guard_player", static_cast<double>( host.getID().get_value() ) );
                CHECK( call( 3, "CONFIRM", recall ).find( "talk:end:" ) == 0 );
                CHECK( person.is_guarding() );
            }
        }
    }
    SECTION( "abilities show the contacted follower's real skills without a host window" ) {
        const auto start = call( menu.zone_revision, "contact" );
        const auto panel = call( 1, "CONFIRM", choose( start, "about your abilities" ) );
        CHECK( panel.find( "Encumbrance" ) != std::string::npos );
        const auto skill = skill_id( "fabrication" )->name();
        const int row = choose( panel, skill + "  10/" );
        const auto entry = call( 2, "CONFIRM", row );
        REQUIRE( entry.find( "talk:{" ) == 0 );
        const auto data = json_loader::from_string( entry.substr( 5 ) ).get_object();
        data.allow_omitted_members();
        CHECK( data.get_string( "history" ).find( skill ) != std::string::npos );
        const auto back = call( 3, "CONFIRM", choose( entry, "Back" ) );
        CHECK( choose( back, "about your abilities" ) >= 0 );
        CHECK( npc_orders::leader( person ) == &guest );
    }
    SECTION( "only the current leader can edit live rules and stale clicks do nothing" ) {
        const auto start = call( menu.zone_revision, "contact" );
        const auto panel = call( 1, "CONFIRM", choose( start, "work together" ) );
        const bool was_on = person.rules.has_flag( ally_rule::use_guns );
        // The silencer rule also contains "ranged weapons" and may appear first.
        const int guns = choose( panel, was_on ? "will use ranged weapons" : "will not use ranged weapons" );
        CHECK( panel.find( "recharge power CBMs" ) == std::string::npos );
        SECTION( "toggle, aim, engage, then close without applying the same click twice" ) {
            const auto updated = call( 2, "CONFIRM", guns );
            REQUIRE( updated.find( "talk:{" ) == 0 );
            CHECK( person.rules.has_flag( ally_rule::use_guns ) != was_on );
            call( 2, "CONFIRM", guns );
            CHECK( person.rules.has_flag( ally_rule::use_guns ) != was_on );
            const auto aimed = call( 3, "CONFIRM", choose( updated, "not bother to aim" ) );
            CHECK( person.rules.aim == aim_rule::SPRAY );
            const auto passive = call( 4, "CONFIRM", choose( aimed, "unless their life depends on it" ) );
            CHECK( person.rules.engagement == combat_engagement::NONE );
            const auto back = call( 5, "CONFIRM", choose( passive, "Back" ) );
            CHECK( choose( back, "work together" ) >= 0 );
            CHECK( npc_orders::leader( person ) == &guest );
        }
        SECTION( "a concurrent rules change invalidates the page" ) {
            person.rules.aim = aim_rule::STRICTLY_PRECISE;
            CHECK( call( 2, "CONFIRM", guns ).find( "talk:end:" ) == 0 );
            CHECK( person.rules.has_flag( ally_rule::use_guns ) == was_on );
            CHECK( person.rules.aim == aim_rule::STRICTLY_PRECISE );
        }
        SECTION( "losing the leader binding invalidates the page even face to face" ) {
            person.remove_value( "mp_follow_player" );
            CHECK( call( 2, "CONFIRM", guns ).find( "talk:end:" ) == 0 );
            CHECK( person.rules.has_flag( ally_rule::use_guns ) == was_on );
        }
        SECTION( "reset requires separate confirmation" ) {
            const auto changed = call( 2, "CONFIRM", choose( panel, "not bother to aim" ) );
            const auto confirm = call( 3, "CONFIRM", choose( changed, "Default ALL" ) );
            CHECK( person.rules.aim == aim_rule::SPRAY );
            const auto cancelled = call( 4, "CONFIRM", choose( confirm, "Cancel" ) );
            CHECK( person.rules.aim == aim_rule::SPRAY );
            const auto again = call( 5, "CONFIRM", choose( cancelled, "Default ALL" ) );
            CHECK( call( 6, "CONFIRM", choose( again, "Default ALL" ) ).find( "talk:{" ) == 0 );
            CHECK( person.rules.aim == npc_follower_rules().aim );
        }
    }
    SECTION( "implanted allies expose both CBM rule groups" ) {
        person.add_bionic( bionic_id( "bio_power_storage" ) );
        const auto start = call( menu.zone_revision, "contact" );
        const auto panel = call( 1, "CONFIRM", choose( start, "work together" ) );
        const auto updated = call( 2, "CONFIRM", choose( panel, "90% of total power" ) );
        CHECK( person.rules.cbm_recharge == cbm_recharge_rule::CBM_RECHARGE_ALL );
        CHECK( call( 3, "CONFIRM", choose( updated, "reserve 100%" ) ).find( "talk:{" ) == 0 );
        CHECK( person.rules.cbm_reserve == cbm_reserve_rule::CBM_RESERVE_ALL );
    }
    SECTION( "another leader invalidates an offered contact" ) {
        person.remove_value( "mp_follow_player" );
        CHECK( call( menu.zone_revision, "contact" ).find( "talk:end:" ) == 0 );
        server.next_request = {};
        inventory_snapshot reopened;
        REQUIRE( reopened.read( server.handle( guest, here, "open" ) ) );
        CHECK( reopened.records.followers.empty() );
    }
    SECTION( "loss of sight or radio ends the call without any order" ) {
        const auto talk = call( menu.zone_revision, "contact" );
        REQUIRE( talk.find( "talk:{" ) == 0 );
        if( radio ) {
            guest.remove_weapon();
        } else {
            person.setpos( here, tripoint_bub_ms( 96, 65, 0 ) );
        }
        CHECK( call( 1, "keep" ).find( "talk:end:" ) == 0 );
        CHECK( person.is_following() );
        CHECK_FALSE( npc_orders::speaking( person ) );
    }
    SECTION( "travel previews stay personal until a matching order is confirmed" ) {
        const auto from = person.pos_abs_omt();
        const auto goal = from + point( 2, 0 );
        const auto middle = from + point( 1, 0 );
        const auto camp_pos = from + point( 0, 1 );
        const auto before = overmap_buffer.ter( goal );
        const auto old_middle = overmap_buffer.ter( middle );
        const auto old_camp = overmap_buffer.ter( camp_pos );
        const auto sight = overmap_buffer.seen( camp_pos );
        const auto cell = overmap_buffer.get_existing_om_global( camp_pos );
        REQUIRE( cell.om );
        REQUIRE_FALSE( overmap_buffer.find_camp( camp_pos.xy() ) );
        basecamp camp( "Scout station", camp_pos );
        camp.set_owner( guest.get_faction()->id );
        overmap_buffer.add_camp( camp );
        const on_out_of_scope reset( [&] {
            if( const auto found = overmap_buffer.find_camp( camp_pos.xy() ) ) {
                basecamp copy = **found;
                overmap_buffer.remove_camp( copy );
            }
            overmap_buffer.ter_set( goal, before );
            overmap_buffer.ter_set( middle, old_middle );
            overmap_buffer.ter_set( camp_pos, old_camp );
            cell.om->set_seen( cell.local, sight, true );
        } );
        for( const auto &tile : { goal, middle, camp_pos } ) {
            overmap_buffer.ter_set( tile, oter_str_id( "road_nesw" ).id() );
        }
        overmap_buffer.set_seen( camp_pos, om_vision_level::full );
        guest.camps.insert( camp_pos );
        guest.omt_path = { goal, middle };
        const auto start = call( menu.zone_revision, "contact" );
        const auto choices = call( 1, "CONFIRM", choose( start, "Please go to this location" ) );
        if( radio ) {
            CHECK( choose( choices, "My current location" ) > 0 );
        }
        const int destination = choose( choices, "My destination" );
        const int station = choose( choices, "Scout station" );
        const auto previous_goal = person.goal;
        const auto previous_path = person.omt_path;
        const auto unchanged = [&] {
            CHECK( person.goal == previous_goal );
            CHECK( person.omt_path == previous_path );
            CHECK( person.is_following() );
        };
        SECTION( "owner confirms a route only after seeing the estimate" ) {
            const auto preview = call( 2, "CONFIRM", destination );
            CHECK( preview.find( "Tiles to travel" ) != std::string::npos );
            const auto quote = json_loader::from_string( preview.substr( 5 ) ).get_object();
            quote.allow_omitted_members();
            std::vector<tripoint_abs_omt> route;
            REQUIRE( quote.read( "travel_route", route ) );
            REQUIRE( route.size() >= 2 );
            CHECK( route.front() == goal );
            CHECK( route.back() == from );
            inventory_snapshot preview_map;
            preview_map.revision = menu.revision;
            preview_map.map_center = from;
            preview_map.map_radius = 4;
            const auto atlas = server.handle( guest, here, preview_map.atlas_request(), { from }, 2s );
            REQUIRE( preview_map.read_atlas( atlas ) );
            CHECK( preview_map.atlas.count( from ) );
            CHECK_FALSE( preview_map.atlas.count( goal ) );
            unchanged();
            const auto answer = call( 3, "CONFIRM", choose( preview, "Confirm route" ) );
            CAPTURE( answer );
            CHECK( ( answer.find( "ten-four" ) != std::string::npos ) == radio );
            REQUIRE( person.is_travelling() );
            REQUIRE_FALSE( person.omt_path.empty() );
            CHECK( person.goal == goal );
            CHECK( person.omt_path.front() == goal );
            CHECK( person.maybe_get_value( "mp_follow_player" ) );
            CHECK( call( 3, "CONFIRM", 1 ) == answer );
            CHECK( person.is_travelling() );
            call( 4, "QUIT" );
            std::string report;
            follower_contact( guest, person, here, &report );
            CHECK_FALSE( report.empty() );
            std::string unrelated;
            CHECK( follower_contact( host, person, here, &unrelated ) == 0 );
            CHECK( unrelated.empty() );
            if( radio ) {
                person.setpos( here, tripoint_bub_ms( 114, 65, 0 ) );
                person.goal = person.pos_abs_omt();
                // Earlier inventory and conversation messages share this queue.
                // Check that none of them reported a premature arrival.
                while( const auto *notice = realtime::guest_notice( guest ) ) {
                    CAPTURE( *notice );
                    REQUIRE( notice->find( "arrived" ) == std::string::npos );
                    realtime::consume_guest_notice( guest );
                }
                person.reach_omt_destination();
                REQUIRE( person.is_guarding() );
                REQUIRE( realtime::guest_notice( guest ) );
                CHECK( realtime::guest_notice( guest )->find( "arrived" ) != std::string::npos );
                CHECK_FALSE( realtime::guest_notice( host ) );
                realtime::consume_guest_notice( guest );
            }
        }
        SECTION( "a different active destination is never substituted" ) {
            const auto preview = call( 2, "CONFIRM", destination );
            guest.omt_path = { middle };
            CHECK( call( 3, "CONFIRM", choose( preview, "Confirm route" ) ).find( "talk:end:" ) == 0 );
            unchanged();
        }
        SECTION( "the follower must still belong to this player" ) {
            const auto preview = call( 2, "CONFIRM", destination );
            person.remove_value( "mp_follow_player" );
            CHECK( call( 3, "CONFIRM", choose( preview, "Confirm route" ) ).find( "talk:end:" ) == 0 );
            unchanged();
        }
        SECTION( "camp ownership and knowledge are rechecked" ) {
            const auto preview = call( 2, "CONFIRM", station );
            const auto found = overmap_buffer.find_camp( camp_pos.xy() );
            REQUIRE( found );
            ( *found )->set_owner( faction_id( "no_faction" ) );
            CHECK( call( 3, "CONFIRM", choose( preview, "Confirm route" ) ).find( "talk:end:" ) == 0 );
            unchanged();
        }
        SECTION( "cancel never changes the NPC's original route" ) {
            const auto preview = call( 2, "CONFIRM", station );
            CHECK( call( 3, "CONFIRM", choose( preview, "Cancel" ) ).find( "talk:end:" ) == 0 );
            unchanged();
        }
    }
    if( radio ) {
        SECTION( "a remote guard order keeps the caller's faction report" ) {
            const auto wire = call( menu.zone_revision, "contact" );
            REQUIRE( wire.find( "talk:{" ) == 0 );
            const auto response = json_loader::from_string( wire.substr( 5 ) ).get_object();
            response.allow_omitted_members();
            const auto rows = response.get_string_array( "lines" );
            const auto guard = std::find_if( rows.begin(), rows.end(), []( const std::string &line ) {
                return line.find( "Stay at your current position" ) != std::string::npos;
            } );
            REQUIRE( guard != rows.end() );
            CHECK( call( 1, "CONFIRM", static_cast<int>( guard - rows.begin() ) ).find( "talk:end:" ) == 0 );
            REQUIRE( person.is_guarding() );
            server.next_request = {};
            inventory_snapshot reopened;
            REQUIRE( reopened.read( server.handle( guest, here, "open" ) ) );
            REQUIRE( reopened.records.followers.size() == 1 );
            CHECK( reopened.records.followers.front().first == id.get_value() );
        }
    }
}

TEST_CASE( "dialogue_pages_keep_every_original_choice_and_reject_out_of_page_indices",
           "[mp_dialogue_pages][mp_npc]" )
{
    using fp3d_multiplayer::response_page;
    const int count = GENERATE( 0, 1, 127, 128, 129, 252, 253, 610 );
    CAPTURE( count );
    response_page page;
    std::vector<std::string> lines;
    for( int i = 0; i < count; ++i ) {
        lines.push_back( "选项" + std::to_string( i ) );
    }
    int cursor = 0;
    for( ;; ) {
        const auto shown = page.display( lines );
        REQUIRE( shown.size() <= response_page::limit );
        CHECK( page.select( count, -1 ) == response_page::invalid );
        CHECK( page.select( count, static_cast<int>( shown.size() ) ) == response_page::invalid );
        const auto begin = page.offset;
        for( size_t row = 0; row < shown.size() && shown[row].find( "选项" ) == 0; ++row ) {
            REQUIRE( cursor < count );
            REQUIRE( page.select( count, static_cast<int>( row ) ) == cursor );
            CHECK( shown[row] == lines[cursor++] );
        }
        if( cursor == count ) {
            break;
        }
        REQUIRE( page.select( count, static_cast<int>( shown.size() ) - 1 ) == response_page::moved );
        REQUIRE( page.offset > begin );
    }
    while( page.offset ) {
        const auto begin = page.offset;
        const auto previous = std::min( response_page::span, lines.size() - begin );
        REQUIRE( page.select( count, static_cast<int>( previous ) ) == response_page::moved );
        REQUIRE( page.offset < begin );
        CHECK( page.select( count, 0 ) == static_cast<int>( page.offset ) );
    }
}

TEST_CASE( "guest_faction_records_follow_personal_knowledge_and_current_camp_ownership",
           "[mp_zone][mp_camp][mp_records]" )
{
    using namespace fp3d_multiplayer;
    clear_map();
    clear_avatar();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73210 ) );
    guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    REQUIRE( guest.get_faction() );
    const auto center = guest.pos_abs_omt() + point( 2, 1 );
    REQUIRE_FALSE( overmap_buffer.find_camp( center.xy() ) );
    basecamp created( "Maple", center );
    created.set_owner( guest.get_faction()->id );
    overmap_buffer.add_camp( created );
    const on_out_of_scope cleanup( [&] {
        if( const auto left = overmap_buffer.find_camp( center.xy() ) ) {
            basecamp copy = **left;
            overmap_buffer.remove_camp( copy );
        }
        clear_avatar();
    } );
    host.camps.insert( center );
    host.add_snippet( snippet_id( "note_child_4" ) );
    host.set_knows_creature_type( mtype_id( "mon_zombie" ) );
    const auto found = overmap_buffer.find_camp( center.xy() );
    REQUIRE( found );
    auto &site = **found;
    inventory_session server;
    inventory_snapshot menu;
    REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
    CHECK( menu.records.camps.empty() );
    CHECK( menu.records.lore.empty() );
    CHECK( menu.records.sightings.empty() );
    guest.camps.insert( center );
    guest.add_snippet( snippet_id( "note_child_2" ) );
    guest.add_snippet( snippet_id( "artisan_prototypes_1" ) ); // Unnamed
    guest.set_knows_creature_type( mtype_id( "mon_dog" ) );
    const auto poll = [&] {
        server.next_zones = {};
        return server.handle( guest, here, "zones:" + std::to_string( menu.revision ) +
                              ":" + std::to_string( menu.zone_revision ) );
    };
    REQUIRE( menu.read_zones( poll() ) );
    CHECK( poll().empty() );
    REQUIRE( menu.records.camps.size() == 1 );
    const auto &row = menu.records.camps.front();
    CHECK( row[0] == center.to_string() );
    CHECK( row[1] == "Maple" );
    const auto lines = faction_reports::camp( site, guest );
    REQUIRE( lines.size() == 6 );
    for( const auto &line : lines ) {
        CHECK( row[2].find( remove_color_tags( line.second ) ) != std::string::npos );
    }
    REQUIRE( menu.records.lore.size() == 1 );
    CHECK( menu.records.lore.front() == "note_child_2" );
    REQUIRE( menu.records.sightings.size() == 1 );
    CHECK( menu.records.sightings.front() == "mon_dog" );
    CHECK( faction_reports::creature( *mtype_id( "mon_dog" ) ).size() >= 5 );
    menu.rename_camp( 0, "<u_name>" );
    CHECK( menu.pending.empty() );
    menu.rename_camp( 0, std::string( 26, 'a' ) );
    CHECK( menu.pending.empty() );
    menu.rename_camp( 0, "东岸" );
    REQUIRE_FALSE( menu.pending.empty() );
    const int changed = GENERATE( 0, 1, 2, 3, 4, 5 );
    CAPTURE( changed );
    if( changed == 1 ) {
        site.set_name( "Moved on" );
    } else if( changed == 2 ) {
        site.set_owner( faction_id( "no_faction" ) );
    } else if( changed == 3 ) {
        guest.camps.erase( center );
    } else if( changed == 4 ) {
        guest.setID( character_id( 73211 ), true );
    } else if( changed == 5 ) {
        const auto at = menu.pending.find( "东岸" );
        REQUIRE( at != std::string::npos );
        menu.pending.replace( at, std::string( "东岸" ).size(), "<u_name>" );
    }
    server.next_request = {};
    inventory_snapshot updated;
    const auto reply = server.handle( guest, here, menu.pending );
    if( changed != 4 || !reply.empty() ) {
        REQUIRE( updated.read( reply ) );
        CHECK( updated.feedback.empty() == ( changed == 0 ) );
        CHECK( updated.records.camps.empty() == ( changed == 2 || changed == 3 ) );
        CHECK( updated.records.lore == menu.records.lore );
        CHECK( updated.records.sightings == menu.records.sightings );
    }
    CHECK( site.camp_name() == ( changed == 0 ? "东岸" : changed == 1 ? "Moved on" : "Maple" ) );
    CHECK_FALSE( host.has_seen_snippet( snippet_id( "note_child_2" ) ) );
    CHECK_FALSE( host.get_known_monsters().count( mtype_id( "mon_dog" ) ) );
}

TEST_CASE( "guest_shared_cargo_zones_require_the_original_accessible_part", "[mp_zone][mp_vehicle_zone]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_vehicles();
    set_time_to_day();
    auto &here = get_map();
    auto &zones = zone_manager::get_manager();
    zones.clear();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope restore( [&] {
        zones.clear();
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73148 ) );
    const tripoint_bub_ms origin( 62, 60, 0 );
    guest.setpos( here, origin );
    const auto site = origin + point::east;
    const auto pos = here.get_abs( site );
    const faction_id team( "your_followers" );
    const zone_type_id type( "LOOT_UNSORTED" );
    auto *car = here.add_vehicle( vproto_id( "none" ), site, 0_degrees, 0, 0, false );
    REQUIRE( car );
    car->realtime_entity_id = 1005;
    car->set_owner( team );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int bay = car->install_part( here, point_rel_ms::zero, vpart_id( "trunk" ) );
    REQUIRE( bay >= 0 );
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    const auto submit = [&]( const std::string &payload ) {
        server.next_request = {};
        inventory_snapshot result;
        REQUIRE_FALSE( payload.empty() );
        REQUIRE( result.read( server.handle( guest, here, payload ) ) );
        return result;
    };
    auto panel = submit( "open" );
    panel.edit_zone( -1 );
    auto menu = submit( panel.pending );
    REQUIRE( menu.editing_zone );
    auto &editor = *menu.editing_zone;
    REQUIRE( editor.mask[zone_editor::width * zone_editor::radius + zone_editor::radius + 1] == 'V' );
    REQUIRE( editor.cargo.empty() );
    editor.name = "Mobile";
    editor.type = type.str();
    editor.bounds = { 1, 0, 1, 0 };
    editor.vehicle_bound = true;

    SECTION( "loss of authority or an invalid binding cannot create even a fixed zone" ) {
        const int change = GENERATE( 0, 1, 2, 3, 4, 5, 6, 7 );
        CAPTURE( change );
        if( change == 0 ) {
            car->is_locked = true;
        } else if( change == 1 ) {
            car->velocity = 100;
        } else if( change == 2 ) {
            ++car->realtime_entity_id;
        } else if( change == 3 ) {
            ++car->part( bay ).realtime_part_id;
        } else if( change == 4 ) {
            car->set_owner( faction_id( "no_faction" ) );
        } else if( change == 5 ) {
            editor.vehicle_bound = false;
        } else if( change == 6 ) {
            editor.type = "FARM_PLOT";
        } else {
            editor.bounds[0] = 0;
        }
        menu.save_zone();
        const auto rejected = submit( menu.pending );
        CHECK_FALSE( rejected.feedback.empty() );
        CHECK( car->loot_zones.empty() );
        CHECK( zones.get_zones( team ).empty() );
    }
    SECTION( "creation, toggle, edit and removal follow the selected cargo" ) {
        menu.save_zone();
        auto created = submit( menu.pending );
        REQUIRE( created.feedback.empty() );
        REQUIRE( car->loot_zones.size() == 1 );
        REQUIRE( created.editable_zones.count( 0 ) );
        REQUIRE( zones.has( type, pos, team ) );
        created.toggle_zone( 0 );
        auto disabled = submit( created.pending );
        REQUIRE( disabled.feedback.empty() );
        CHECK_FALSE( zones.has( type, pos, team ) );
        disabled.edit_zone( 0 );
        auto rename = submit( disabled.pending );
        REQUIRE( rename.editing_zone );
        CHECK( rename.editing_zone->vehicle_bound );
        rename.editing_zone->name = "Cargo";
        rename.save_zone();
        auto renamed = submit( rename.pending );
        REQUIRE( renamed.feedback.empty() );
        REQUIRE( car->loot_zones.size() == 1 );
        CHECK( car->loot_zones.begin()->second.get_name() == "Cargo" );
        CHECK( car->loot_zones.begin()->second.get_is_vehicle() );
        CHECK_FALSE( zones.has( type, pos, team ) );
        renamed.edit_zone( 0 );
        auto remove = submit( renamed.pending );
        REQUIRE( remove.editing_zone );
        const bool replaced = GENERATE( false, true );
        if( replaced ) {
            ++car->part( bay ).realtime_part_id;
        }
        remove.save_zone( true );
        const auto after = submit( remove.pending );
        CHECK( after.feedback.empty() == !replaced );
        CHECK( car->loot_zones.empty() == !replaced );
        CHECK( zones.get_zones( team ).empty() == !replaced );
    }
}

TEST_CASE( "guest_special_zone_editor_round_trips_native_options", "[mp_zone][mp_zone_options]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &zones = zone_manager::get_manager();
    zones.clear();
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73148 ) );
    guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    const on_out_of_scope restore( [&] {
        tracker.set_continuous_projection( previous );
        zones.clear();
        clear_avatar();
    } );
    const auto origin = guest.pos_abs();
    const faction_id allies( "your_followers" );
    const itype_id carrot( "seed_carrot" );
    const itype_id wheat( "seed_wheat" );
    item seeds( carrot, calendar::turn, 1 );
    item others( wheat, calendar::turn, 1 );
    REQUIRE( guest.wield( seeds ) );
    REQUIRE( get_avatar().wield( others ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    inventory_session server;
    const auto submit = [&]( const std::string &payload ) {
        server.next_request = {};
        inventory_snapshot result;
        REQUIRE_FALSE( payload.empty() );
        REQUIRE( result.read( server.handle( guest, here, payload ) ) );
        return result;
    };
    if( GENERATE( false, true ) ) {
        // Only the guest's own nearby private seed stock is offered.
        const zone_type_id seed_zone( "LOOT_SEEDS" );
        const auto host_tile = guest.pos_bub( here ) + point::west;
        const auto guest_tile = guest.pos_bub( here ) + point::east;
        const auto shift = here.get_abs( host_tile ) - get_avatar().pos_abs();
        zones.add( "Host", seed_zone, allies, false, true, shift, shift );
        REQUIRE( zones.has( seed_zone, here.get_abs( host_tile ) ) );
        REQUIRE( zone_manager::store_personal_zones( guest, {
            zone_data( "Guest", seed_zone, allies, false, true, tripoint_rel_ms::east, tripoint_rel_ms::east )
        } ) );
        const itype_id tomato( "seed_tomato" );
        here.add_item_or_charges( host_tile, item( wheat, calendar::turn, 1 ) );
        here.add_item_or_charges( guest_tile, item( tomato, calendar::turn, 1 ) );
        auto opened = submit( "open" );
        opened.edit_zone( -1 );
        const auto edit = submit( opened.pending );
        REQUIRE( edit.editing_zone );
        CHECK( edit.editing_zone->seeds.count( carrot.str() ) == 1 );
        CHECK( edit.editing_zone->seeds.count( tomato.str() ) == 1 );
        CHECK_FALSE( edit.editing_zone->seeds.count( wheat.str() ) );
        return;
    }
    auto panel = submit( "open" );
    panel.edit_zone( -1 );
    auto menu = submit( panel.pending );
    REQUIRE( menu.editing_zone );
    auto &editor = *menu.editing_zone;
    editor.name = "Test zone";
    const std::string kind = GENERATE( "FARM_PLOT", "CONSTRUCTION_BLUEPRINT", "LOOT_CUSTOM",
                                      "UNLOAD_ALL", "AUTO_EAT" );
    CAPTURE( kind );
    const zone_type_id type( kind );
    editor.type = kind;
    auto &options = editor.options;
    if( kind == "FARM_PLOT" ) {
        REQUIRE( editor.seeds.count( carrot.str() ) );
        CHECK_FALSE( editor.seeds.count( wheat.str() ) );
        options.selection = carrot.str();
    } else if( kind == "CONSTRUCTION_BLUEPRINT" ) {
        options.selection = "dig_a_shallow_pit";
    } else if( kind == "LOOT_CUSTOM" ) {
        options.selection = "carrot";
    } else if( kind == "UNLOAD_ALL" ) {
        options.mods = options.molle = options.sparse = options.always = true;
        options.threshold = 7;
    } else {
        options.ignore = true;
    }
    menu.save_zone();
    auto saved = submit( menu.pending );
    REQUIRE( saved.feedback.empty() );
    REQUIRE( saved.zone_names.size() == 1 );
    const auto *zone = zones.get_zone_at( origin, type, allies );
    REQUIRE( zone );
    REQUIRE( zone->has_options() );
    const auto &actual = zone->get_options();
    if( kind == "FARM_PLOT" ) {
        const auto &plot = dynamic_cast<const plot_options &>( actual );
        CHECK( plot.get_seed() == carrot );
        CHECK( plot.get_mark() == "carrot" );
    } else if( kind == "CONSTRUCTION_BLUEPRINT" ) {
        const auto &plan = dynamic_cast<const blueprint_options &>( actual );
        REQUIRE( plan.get_index().is_valid() );
        CHECK( plan.get_index()->group.str() == options.selection );
        CHECK( plan.get_mark() == plan.get_index()->post_terrain );
    } else if( kind == "LOOT_CUSTOM" ) {
        const item food( itype_id( "carrot" ) );
        CHECK( zones.custom_loot_has( origin, &food, type, allies ) );
    } else if( kind == "UNLOAD_ALL" ) {
        const auto &unload = dynamic_cast<const unload_options &>( actual );
        CHECK( unload.unload_mods() );
        CHECK( unload.unload_molle() );
        CHECK( unload.unload_sparse_only() );
        CHECK( unload.unload_sparse_threshold() == 7 );
        CHECK( unload.unload_always() );
    } else {
        CHECK( dynamic_cast<const ignorable_options &>( actual ).get_ignore_contents() );
    }

    saved.edit_zone( 0 );
    auto editing = submit( saved.pending );
    REQUIRE( editing.editing_zone );
    auto &current = editing.editing_zone->options;
    CHECK( current.selection == options.selection );
    CHECK( current.ignore == options.ignore );
    CHECK( current.sparse == options.sparse );
    CHECK( current.mods == options.mods );
    CHECK( current.molle == options.molle );
    CHECK( current.threshold == options.threshold );
    CHECK( current.always == options.always );
    SECTION( "a zone can change type and lose its old options" ) {
        editing.editing_zone->type = "LOOT_UNSORTED";
        editing.save_zone();
        const auto updated = submit( editing.pending );
        REQUIRE( updated.feedback.empty() );
        CHECK_FALSE( zones.get_zone_at( origin, type, allies ) );
        const auto *plain = zones.get_zone_at( origin, zone_type_id( "LOOT_UNSORTED" ), allies );
        REQUIRE( plain );
        CHECK_FALSE( plain->has_options() );
    }
    SECTION( "an option-only change by another player invalidates the old editor" ) {
        editing.save_zone( true );
        zones.clear();
        zones.add( editor.name, type, allies, false, true, origin, origin );
        const auto stale = submit( editing.pending );
        CHECK_FALSE( stale.feedback.empty() );
        CHECK( zones.get_zone_at( origin, type, allies ) );
    }
}

TEST_CASE( "wielded_dynamite_use_from_inventory", "[modern_inventory_actions][held_use]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 73149 ) );
    guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    const bool remote = GENERATE( false, true );
    avatar &who = remote ? guest : host;
    REQUIRE( who.wear_item( item( itype_id( "backpack" ) ), false ) );
    item lighter( itype_id( "lighter" ) );
    lighter.ammo_set( itype_id( "butane" ), 6 );
    REQUIRE( who.i_add( lighter ) );
    who.set_wielded_item( item( itype_id( "dynamite" ) ) );
    auto held = who.get_wielded_item();
    held->realtime_item_id = 73150;
    if( remote ) {
        inventory_session server;
        const auto send = [&]( const std::string &request ) {
            inventory_snapshot result;
            server.next_request = {};
            REQUIRE( result.read( server.handle( guest, here, request ) ) );
            return result;
        };
        auto menu = send( "open" );
        const auto row = std::find_if( menu.details.begin(), menu.details.end(),
        []( const auto &entry ) { return entry.id == 73150; } );
        REQUIRE( row != menu.details.end() );
        const size_t index = row - menu.details.begin();
        REQUIRE( menu.view.entries[index].equipped );
        menu.request( index, "use_options" );
        auto choices = send( menu.pending );
        REQUIRE( choices.use_index );
        REQUIRE( choices.use_choices.size() == 1 );
        const auto &option = choices.use_choices.front();
        REQUIRE( option.enabled );
        REQUIRE( option.method == "mechanical_switch" );
        choices.request( *choices.use_index, option.method );
        CHECK( send( choices.pending ).feedback.empty() );
        CHECK_FALSE( host.get_wielded_item() );
    } else {
        const auto options = fp3d_inventory::use_options( held, who, here, true );
        REQUIRE( options.size() == 1 );
        REQUIRE( options.front().enabled );
        fp3d_inventory::operation action;
        action.kind = fp3d_inventory::operation_kind::use;
        action.items.emplace_back( held, 1 );
        action.use_method = options.front().method;
        REQUIRE( fp3d_inventory::execute( action, who, here ) );
    }
    REQUIRE( who.get_wielded_item() );
    CHECK( who.get_wielded_item()->typeId() == itype_id( "dynamite_act" ) );
    who.remove_weapon();
}

TEST_CASE( "guest_inventory_uses_the_observers_knowledge_and_preserves_pocket_data",
           "[fp3d][mp_inspect][guest_parity]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar guest;
    clear_character( guest );
    auto &here = get_map();
    guest.setpos( here, tripoint_bub_ms( 62, 60, 0 ) );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    auto &host = get_avatar();
    inventory_session server;
    inventory_snapshot menu;
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] {
        guest.cancel_activity();
        tracker.set_continuous_projection( previous );
    } );

    SECTION( "mission coordinates and deadline come from the guest's journal" ) {
        guest.setID( character_id( 73148 ) );
        mission::clear_all();
        const on_out_of_scope clear_missions( [&] {
            guest.reset_all_missions();
            mission::clear_all();
        } );
        auto *job = mission::reserve_new( mission_type_id( "TEST_MISSION_GOAL_CONDITION1" ), character_id() );
        REQUIRE( job );
        job->set_assigned_player_id( character_id( -2 ) );
        job->assign( guest );
        const auto destination = guest.pos_abs_omt() + tripoint_rel_omt( 4, 3, 1 );
        job->set_target( destination );
        job->set_deadline( calendar::turn + 3_hours );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.journal.missions.size() == 1 );
        const auto &row = menu.journal.missions.front();
        CHECK( row.destination.find( destination.to_string() ) != std::string::npos );
        CHECK( row.destination.find( guest.pos_abs_omt().to_string() ) != std::string::npos );
        CHECK( row.deadline.find( to_string( job->get_deadline() ) ) != std::string::npos );
        CHECK_FALSE( host.get_active_mission() );
    }
    SECTION( "favorites follow the guest across inventory sessions and can be cleared" ) {
        guest.set_skill_level( skill_id( "fabrication" ), 2 );
        guest.set_knowledge_level( skill_id( "fabrication" ), 2 );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        const auto catalogue = [&]( inventory_session &session, inventory_snapshot &panel, const recipe_id &id,
                                    std::optional<bool> mark ) {
            panel.recipe_request( id, 1, false, false, mark );
            REQUIRE_FALSE( panel.pending.empty() );
            session.next_request = {};
            const auto reply = session.handle( guest, here, std::exchange( panel.pending, std::string() ) );
            REQUIRE( panel.read_recipe( reply ) );
        };
        catalogue( server, menu, recipe_id( "" ), std::nullopt );
        REQUIRE_FALSE( menu.recipes.empty() );
        const recipe_id id = menu.recipes.front().id;
        catalogue( server, menu, id, true );
        REQUIRE( menu.favorites.count( id ) == 1 );
        CHECK_FALSE( host.maybe_get_value( "fp3d_favorite_" + id.str() ) );
        inventory_session fresh;
        inventory_snapshot reopened;
        REQUIRE( reopened.read( fresh.handle( guest, here, "open" ) ) );
        catalogue( fresh, reopened, recipe_id( "" ), std::nullopt );
        CHECK( reopened.favorites.count( id ) == 1 );
        catalogue( fresh, reopened, id, false );
        CHECK( reopened.favorites.count( id ) == 0 );
    }
    SECTION( "ability pages refresh current power, available mutations and hands-free mode" ) {
        peer_view ui;
        ui.inventory = std::make_shared<inventory_snapshot>();
        auto &live = *ui.inventory;
        const bionic_id emp( "bio_emp" );
        const trait_id trait( "NIGHTVISION" );
        guest.add_bionic( bionic_id( "bio_power_storage" ) );
        guest.add_bionic( emp );
        guest.set_power_level( guest.get_max_power_level() );
        REQUIRE( live.read( server.handle( guest, here, "open" ) ) );
        const auto ready = [&]() {
            return std::any_of( live.implants.begin(), live.implants.end(), [&]( const auto &bio ) {
                return bio.id == emp && bio.targeted && bio.enough;
            } );
        };
        REQUIRE( ready() );
        const auto initial = live.power;
        const bool hands = live.hands_free;
        guest.set_power_level( 0_kJ );
        guest.set_mutation( trait );
        guest.martial_arts_data->keep_hands_free = !hands;
        const auto update = server.handle( guest, here, "health:0" );
        ui.menu = fp3d_modern_ui::open_peer_inventory( ui.inventory );
        live.page = 0;
        ui.receive_inventory( update );
        CHECK( live.power == initial );
        live.page = 10;
        ui.receive_inventory( update );
        CHECK_FALSE( ready() );
        CHECK( live.power != initial );
        CHECK( live.hands_free != hands );
        CHECK( std::count( live.functioning.begin(), live.functioning.end(), trait ) == 1 );
        guest.unset_mutation( trait );
        guest.set_power_level( guest.get_max_power_level() );
        server.next_health = {};
        live.page = 9;
        ui.receive_inventory( server.handle( guest, here, "health:1" ) );
        CHECK( ready() );
        CHECK( std::count( live.functioning.begin(), live.functioning.end(), trait ) == 0 );
        live.page = 11;
        ui.receive_inventory( update );
        CHECK( ready() );
        server.next_health = {};
        guest.martial_arts_data->keep_hands_free = hands;
        ui.receive_inventory( server.handle( guest, here, "health:2" ) );
        CHECK( live.hands_free == hands );
        CHECK( ready() );
    }
    SECTION( "carried groups, bags and pockets reopen per guest across inventory sessions" ) {
        guest.setID( character_id( 73148 ) );
        item bag( itype_id( "duffelbag" ) );
        bag.realtime_item_id = 77651;
        REQUIRE( guest.wear_item( bag, false ) );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.size() == 1 );
        REQUIRE( menu.details[0].pockets.size() == 2 );
        const auto id = menu.details[0].id;
        REQUIRE( id );
        const int pocket = menu.view.groups[menu.details[0].pockets.front()].pocket_index;
        const auto change = [&]( std::uint64_t item_id, int part, bool open ) {
            menu.expand( item_id, part, open );
            CHECK( menu.expanded( item_id, part, !open ) == open );
            CHECK( server.handle( guest, here, menu.tree_pending ).empty() );
        };
        change( 0, -1, false );
        change( id, -1, true );
        change( id, pocket, true );
        change( id, 9999, true );
        change( id + 1, -1, true );
        CHECK_FALSE( host.maybe_get_value( "fp3d_guest_tree" ) );

        // Exercise the same character file as a disconnect and a fresh server process.
        guest.name = "Traveller";
        menu.request_diary( "read", -1 );
        REQUIRE( menu.read_diary( server.handle( guest, here, menu.pending ) ) );
        menu.pending.clear();
        menu.request_diary( "new", -1, "旅途记录" );
        server.next_diary = {};
        REQUIRE( menu.read_diary( server.handle( guest, here, menu.pending ) ) );
        character_record record;
        record.world = fp3d_identity::uuid();
        record.native_id = guest.getID().get_value();
        record.owner = "test:traveller";
        record.name = guest.name;
        record.profession = guest.prof->ident().str();
        const auto dir = PATH_INFO::user_dir_path() / ( "qa-diary-" + record.world );
        const auto folder = dir.get_unrelative_path();
        REQUIRE( std::filesystem::create_directory( folder ) );
        const on_out_of_scope cleanup( [&] {
            std::error_code ec;
            std::filesystem::remove_all( folder, ec );
        } );
        REQUIRE( store_character( dir, record, &guest, scenario::generic()->ident().str() ) );
        avatar restored;
        std::string sc;
        REQUIRE( restore_guest( dir, record, restored, sc ) );
        inventory_session reconnect;
        inventory_snapshot reopened;
        REQUIRE( reopened.read( reconnect.handle( restored, here, "open" ) ) );
        REQUIRE( reopened.details.size() == 1 );
        REQUIRE( reopened.details[0].id == id );
        reopened.request_diary( "read", -1 );
        REQUIRE( reopened.read_diary( reconnect.handle( restored, here, reopened.pending ) ) );
        REQUIRE( reopened.diary_entry );
        CHECK( reopened.diary_entry->text == "旅途记录" );
        CHECK( reopened.tree.size() == 3 );
        CHECK_FALSE( reopened.expanded( 0, -1, true ) );
        CHECK( reopened.expanded( id, -1, false ) );
        CHECK( reopened.expanded( id, pocket, false ) );
        reopened.expand( id, -1, false );
        reconnect.next_request = {};
        reconnect.handle( restored, here, "open" );
        reconnect.handle( restored, here, reopened.tree_pending );
        inventory_session fresh;
        inventory_snapshot check;
        REQUIRE( check.read( fresh.handle( restored, here, "open" ) ) );
        CHECK( check.expanded( id, -1, false ) );
    }
    SECTION( "personal zones follow only their saved owner and never enter the host zone file" ) {
        guest.setID( character_id( 73148 ) );
        guest.name = "Sorter";
        auto &manager = zone_manager::get_manager();
        manager.clear();
        const on_out_of_scope cleanup( [&] { manager.clear(); } );
        const zone_type_id type( "LOOT_UNSORTED" );
        const faction_id team( "your_followers" );
        manager.add( "host private", type, team, false, true, tripoint_rel_ms::west, tripoint_rel_ms::west );
        const auto submit = [&]( avatar &who, inventory_session &session, const std::string &request ) {
            session.next_request = {};
            inventory_snapshot result;
            REQUIRE_FALSE( request.empty() );
            REQUIRE( result.read( session.handle( who, here, request ) ) );
            return result;
        };
        auto opened = submit( guest, server, "open" );
        REQUIRE( opened.zone_names.empty() );
        opened.edit_zone( -1, true );
        auto edit = submit( guest, server, opened.pending );
        REQUIRE( edit.editing_zone );
        REQUIRE( edit.editing_zone->personal );
        edit.editing_zone->name = "mine";
        edit.editing_zone->bounds = { 1, 0, 2, 0 };
        edit.editing_zone->type = type.str();
        SECTION( "shared-only types cannot be injected" ) {
            edit.editing_zone->type = "FARM_PLOT";
            edit.save_zone();
            auto rejected = submit( guest, server, edit.pending );
            CHECK_FALSE( rejected.feedback.empty() );
            CHECK( rejected.zone_names.empty() );
        }
        SECTION( "reload, relocate, toggle, rename and delete" ) {
            edit.save_zone();
            auto created = submit( guest, server, edit.pending );
            REQUIRE( created.feedback.empty() );
            REQUIRE( created.zone_names.size() == 1 );
            CHECK( created.zone_names.front().find( "mine" ) != std::string::npos );
            REQUIRE( manager.get_zones().size() == 1 );
            CHECK( manager.get_zones().front().get().get_name() == "host private" );
            avatar other;
            clear_character( other );
            other.setID( character_id( 73149 ) );
            other.setpos( here, guest.pos_bub( here ) + point::south );
            inventory_session third;
            CHECK( submit( other, third, "open" ).zone_names.empty() );
            REQUIRE( manager.guest_loot_view( other, other.pos_abs() ) );
            CHECK_FALSE( manager.guest_loot_view( other, other.pos_abs() )->has( type,
                         host.pos_abs() + point::west, team ) );
            CHECK( manager.has( type, host.pos_abs() + point::west, team ) );
            character_record record;
            record.world = fp3d_identity::uuid();
            record.native_id = guest.getID().get_value();
            record.owner = "test:sorter";
            record.name = guest.name;
            record.profession = guest.prof->ident().str();
            const auto dir = PATH_INFO::user_dir_path() / ( "qa-zones-" + record.world );
            const auto folder = dir.get_unrelative_path();
            REQUIRE( std::filesystem::create_directory( folder ) );
            const on_out_of_scope remove_test_save( [&] {
                std::error_code ec;
                std::filesystem::remove_all( folder, ec );
            } );
            REQUIRE( store_character( dir, record, &guest, scenario::generic()->ident().str() ) );
            avatar restored;
            std::string scenario_id;
            REQUIRE( restore_guest( dir, record, restored, scenario_id ) );
            restored.setpos( here, guest.pos_bub( here ) + point( 6, 0 ) );
            const auto anchor = restored.pos_abs();
            const auto own = manager.guest_loot_view( restored, anchor );
            REQUIRE( own );
            CHECK( own->has( type, anchor + point::east, team ) );
            CHECK_FALSE( own->has( type, guest.pos_abs() + point::east, team ) );
            CHECK_FALSE( manager.has( type, anchor + point::east, team ) );
            inventory_session reconnect;
            auto resumed = submit( restored, reconnect, "open" );
            REQUIRE( resumed.zone_names.size() == 1 );
            resumed.toggle_zone( 0 );
            auto disabled = submit( restored, reconnect, resumed.pending );
            REQUIRE( disabled.feedback.empty() );
            CHECK_FALSE( manager.guest_loot_view( restored, anchor )->has( type, anchor + point::east, team ) );
            disabled.edit_zone( 0 );
            auto rename = submit( restored, reconnect, disabled.pending );
            REQUIRE( rename.editing_zone );
            CHECK( rename.editing_zone->personal );
            CHECK( rename.editing_zone->bounds == edit.editing_zone->bounds );
            rename.editing_zone->name = "new";
            rename.save_zone();
            auto renamed = submit( restored, reconnect, rename.pending );
            REQUIRE( renamed.zone_names.size() == 1 );
            CHECK( renamed.zone_names.front().find( "[-] new" ) == 0 );
            renamed.edit_zone( 0 );
            auto last = submit( restored, reconnect, renamed.pending );
            REQUIRE( last.editing_zone );
            last.save_zone( true );
            CHECK( submit( restored, reconnect, last.pending ).zone_names.empty() );
            CHECK( manager.guest_personal_zones( restored, anchor ).empty() );
            CHECK( manager.has( type, host.pos_abs() + point::west, team ) );
        }
    }
    SECTION( "live faction reports and shared zones stay on the same offer" ) {
        guest.setID( character_id( 73148 ) );
        auto &zones = zone_manager::get_manager();
        zones.clear();
        auto *team = guest.get_faction();
        REQUIRE( team );
        const auto old_name = team->name;
        const on_out_of_scope cleanup( [&] {
            team->name = old_name;
            zones.clear();
        } );
        const zone_type_id type( "LOOT_UNSORTED" );
        const auto origin = guest.pos_abs();
        const auto second = origin + tripoint_rel_ms::east;
        zones.add( "food", type, team->id, false, true, origin, origin );
        zones.cache_data();
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        menu.page = 7;
        CHECK_FALSE( menu.shows_zones() );
        menu.more_section = 1;
        REQUIRE( menu.shows_zones() );
        REQUIRE( menu.zone_names.size() == 1 );
        const auto old_rows = menu.zone_names;
        const auto poll = [&]() {
            server.next_zones = {};
            return server.handle( guest, here, "zones:" + std::to_string( menu.revision ) +
                                  ":" + std::to_string( menu.zone_revision ) );
        };
        CHECK( poll().empty() );
        menu.toggle_zone( 0 );
        const auto stale = std::exchange( menu.pending, {} );
        REQUIRE_FALSE( stale.empty() );
        zones.clear();
        zones.add( "food", type, team->id, false, true, second, second );
        zones.cache_data();
        const auto moved = poll();
        REQUIRE_FALSE( moved.empty() );
        REQUIRE( menu.read_zones( moved ) );
        CHECK( menu.zone_names == old_rows );
        CHECK_FALSE( menu.read_zones( moved ) );
        CHECK( poll().empty() );
        SECTION( "an old click cannot change a new occupant with the same label" ) {
            server.next_request = {};
            inventory_snapshot after;
            REQUIRE( after.read( server.handle( guest, here, stale ) ) );
            CHECK_FALSE( after.feedback.empty() );
            CHECK( zones.has( type, second, team->id ) );
            CHECK_FALSE( after.read_zones( moved ) );
        }
        SECTION( "updates work after a lost reply without overwriting an editor" ) {
            const auto before = menu.faction_names;
            team->name = "Test room";
            const auto report = poll();
            REQUIRE_FALSE( report.empty() );
            CHECK( poll() == report );
            menu.editing_zone.emplace();
            CHECK_FALSE( menu.shows_zones() );
            CHECK_FALSE( menu.read_zones( report ) );
            CHECK( menu.faction_names == before );
            menu.editing_zone.reset();
            REQUIRE( menu.read_zones( report ) );
            CHECK( menu.faction_names != before );
            zones.add( "new", type, team->id, false, true, origin, origin );
            zones.add( "private", type, team->id, false, true, tripoint_rel_ms::west, tripoint_rel_ms::west );
            zones.cache_data();
            REQUIRE( menu.read_zones( poll() ) );
            REQUIRE( menu.zone_names.size() == 2 );
            CHECK_FALSE( menu.read_zones( moved ) );
            menu.toggle_zone( 1 );
            server.next_request = {};
            inventory_snapshot updated;
            REQUIRE( updated.read( server.handle( guest, here, menu.pending ) ) );
            CHECK( updated.feedback.empty() );
            CHECK_FALSE( zones.has( type, origin, team->id ) );
            CHECK( zones.has( type, second, team->id ) );
            zones.clear();
            menu.pending.clear();
            CHECK_FALSE( menu.read_zones( poll() ) );
        }
    }
    SECTION( "shared zones refresh the cache and reject a changed or personal zone" ) {
        guest.setID( character_id( 73148 ) );
        auto &zones = zone_manager::get_manager();
        zones.clear();
        const on_out_of_scope cleanup( [&] { zones.clear(); } );
        const faction_id allies( "your_followers" );
        const zone_type_id type( "LOOT_UNSORTED" );
        const auto pos = guest.pos_abs();
        zones.add( "private", type, allies, false, true, tripoint_rel_ms( 3, 0, 0 ), tripoint_rel_ms( 3, 0, 0 ) );
        zones.add( "shared", type, allies, false, true, pos, pos );
        zones.cache_data();
        REQUIRE( zones.has( type, pos, allies ) );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.zone_names.size() == 1 );
        REQUIRE( menu.editable_zones.count( 0 ) );
        menu.toggle_zone( 0 );
        REQUIRE_FALSE( menu.pending.empty() );
        server.next_request = {};
        inventory_snapshot off;
        REQUIRE( off.read( server.handle( guest, here, menu.pending ) ) );
        CHECK_FALSE( zones.has( type, pos, allies ) );
        CHECK( off.zone_names.front().find( "[-]" ) == 0 );
        server.next_request = {};
        server.handle( guest, here, menu.pending );
        CHECK_FALSE( zones.has( type, pos, allies ) );
        server.next_request = {};
        inventory_snapshot current;
        REQUIRE( current.read( server.handle( guest, here, "open" ) ) );
        current.toggle_zone( 0 );
        zones.clear();
        zones.add( "replacement", type, allies, false, false, pos, pos );
        zones.cache_data();
        server.next_request = {};
        inventory_snapshot rejected;
        REQUIRE( rejected.read( server.handle( guest, here, current.pending ) ) );
        CHECK_FALSE( rejected.feedback.empty() );
        CHECK_FALSE( zones.has( type, pos, allies ) );
        rejected.toggle_zone( 0 );
        server.next_request = {};
        server.handle( guest, here, rejected.pending );
        CHECK( zones.has( type, pos, allies ) );
    }
    SECTION( "a guest's live overmap sight reaches the host and later arrivals on the same floor" ) {
        const auto pos = guest.pos_abs_omt();
        const int range = guest.overmap_modified_sight_range( g->light_level( guest.posz() ) );
        std::map<tripoint_abs_omt, om_vision_level> original;
        for( const auto &tile : points_in_radius( pos, range ) ) {
            original[tile] = overmap_buffer.seen( tile );
        }
        const on_out_of_scope restore_sight( [&] {
            for( const auto &[tile, level] : original ) {
                const auto cell = overmap_buffer.get_existing_om_global( tile );
                if( cell.om && overmap_buffer.seen( tile ) != level ) {
                    cell.om->set_seen( cell.local, level, true );
                }
            }
        } );
        overmap_buffer.ter( pos );
        const auto cell = overmap_buffer.get_existing_om_global( pos );
        REQUIRE( cell.om );
        cell.om->set_seen( cell.local, om_vision_level::unseen, true );
        server.join_survey( {} );
        server.share_sight( guest );
        REQUIRE( overmap_buffer.seen( pos ) == om_vision_level::full );
        const auto revision = overmap_sight_revision();
        server.share_sight( guest );
        CHECK( overmap_sight_revision() == revision );
        inventory_session new_member;
        new_member.join_survey( {} );
        REQUIRE( menu.read( new_member.handle( guest, here, "open" ) ) );
        CHECK( menu.atlas.count( pos ) );
        CHECK( menu.atlas_vision.at( pos ) == static_cast<int>( om_vision_level::full ) );
    }
    SECTION( "room vision merges host and two guest maps, keeps levels and refreshes open windows" ) {
        guest.setID( character_id( 73148 ) );
        avatar other;
        clear_character( other );
        other.setID( character_id( 73149 ) );
        other.setpos( here, tripoint_bub_ms( 63, 60, 0 ) );
        const auto p = guest.pos_abs_omt();
        const auto q = p + point( 1, 0 );
        const auto r = p + point( 2, 0 );
        const auto hidden = p + point( 3, 0 );
        const auto marker = overmap_buffer.note( p );
        std::map<tripoint_abs_omt, om_vision_level> old;
        const int previous_version = savegame_loading_version;
        const on_out_of_scope reset( [&] {
            savegame_loading_version = previous_version;
            overmap_buffer.delete_note( p );
            if( !marker.empty() ) {
                overmap_buffer.add_note( p, marker );
            }
            for( const auto &[pos, vision] : old ) {
                const auto cell = overmap_buffer.get_existing_om_global( pos );
                cell.om->set_seen( cell.local, vision, true );
            }
        } );
        for( const auto &pos : { p, q, r, hidden } ) {
            overmap_buffer.ter( pos );
            const auto cell = overmap_buffer.get_existing_om_global( pos );
            REQUIRE( cell.om );
            old[pos] = overmap_buffer.seen( pos );
            cell.om->set_seen( cell.local, om_vision_level::unseen, true );
        }
        overmap_buffer.add_note( p, "host-only" );
        overmap_buffer.set_seen( p, om_vision_level::outlines );
        server.join_survey( {} );
        peer_view ui;
        ui.inventory = std::make_shared<inventory_snapshot>();
        auto &live = *ui.inventory;
        const auto initial = server.handle( guest, here, "open" );
        CHECK( initial.find( "host-only" ) == std::string::npos );
        REQUIRE( live.read( initial ) );
        REQUIRE( live.atlas.count( p ) );
        CHECK( live.atlas_vision.at( p ) == static_cast<int>( om_vision_level::outlines ) );
        CHECK( live.atlas.at( p ).note.empty() );
        CHECK_FALSE( live.atlas.count( q ) );
        CHECK_FALSE( live.atlas.count( hidden ) );
        live.map_center = p;
        live.map_radius = 4;
        REQUIRE( live.atlas_request().empty() );
        live.map_center = p + tripoint_rel_omt( 1, 0, 0 );
        const auto pan = live.atlas_request();
        REQUIRE( pan.find( "overlap" ) != std::string::npos );
        const auto strip = server.handle( guest, here, pan );
        REQUIRE( live.read_atlas( strip ) );
        CHECK( live.atlas.count( p ) );
        CHECK( live.atlas_request().empty() );
        server.next_atlas = {};

        inventory_session second;
        second.join_survey( { q } );
        REQUIRE( overmap_buffer.seen( q ) == om_vision_level::full );
        const std::set<tripoint_abs_omt> personal;
        std::set<tripoint_abs_omt> empty;
        bool dirty = false;
        const realtime::guest_survey routes{ &empty, &dirty, true };
        CHECK( routes.knows( q ) );
        CHECK_FALSE( routes.knows( hidden ) );
        CHECK( empty.empty() );
        live.page = 4;
        const auto hud = std::string( R"({"tick":43,"version":50,"players":[{"id":3,"x":1.25,"y":-0.5,
        "z":0,"name":"QA","left":false,"layers":["player_male"]}],"hud":{"ping":12,"time":"",
        "temp":"","mission":"","movement":"","noise":"","held":"","variant":"","weapon":"",
        "empty":true,"warnings":[],"effects":[],"body":[[1,1,"white"],[1,1,"white"],[1,1,"white"],
        [1,1,"white"],[1,1,"white"],[1,1,"white"]],"status":[["","",0,0],["","",0,0],
        ["","",0,0],["","",0,0],["","",0,0]],"sounds":[],"survey":)" ) +
                         std::to_string( overmap_sight_revision() ) + "}}";
        REQUIRE( ui.apply_poses( hud ) );
        REQUIRE( live.latest_survey > live.atlas_version );
        const auto update = live.atlas_request();
        REQUIRE_FALSE( update.empty() );
        ui.receive_inventory( server.handle( guest, here, update, personal ) );
        REQUIRE( live.atlas_dirty );
        CHECK( live.atlas.count( q ) );
        CHECK_FALSE( live.atlas.count( hidden ) );
        CHECK( live.atlas_request().empty() );
        live.note( q, "mine" );
        server.next_request = {};
        inventory_snapshot noted;
        REQUIRE( noted.read( server.handle( guest, here, live.pending ) ) );
        CHECK( noted.atlas.at( q ).note == "mine" );

        server.discover_extra( guest, r );
        CHECK( overmap_buffer.seen( r ) == om_vision_level::full );
        inventory_snapshot remote;
        REQUIRE( remote.read( second.handle( other, here, "open", { q } ) ) );
        CHECK( remote.atlas.count( r ) );
        CHECK( remote.atlas.at( q ).note.empty() );
        CHECK( remote.atlas.at( p ).note.empty() );
        CHECK_FALSE( remote.atlas.count( hidden ) );
        inventory_session rejoined;
        rejoined.join_survey( {} );
        rejoined.restore_markers( guest, {} );
        CHECK( rejoined.markers.count( q ) );
        inventory_snapshot later;
        REQUIRE( later.read( rejoined.handle( guest, here, "open" ) ) );
        CHECK( later.atlas.at( q ).note == "mine" );
        CHECK( later.atlas.count( r ) );
        CHECK_FALSE( later.atlas.count( hidden ) );
        CHECK( overmap_buffer.note( p ) == "host-only" );

        const auto cell = overmap_buffer.get_existing_om_global( r );
        std::ostringstream data;
        cell.om->serialize_view( data );
        savegame_loading_version = savegame_version;
        auto restored = std::make_unique<overmap>( project_to<coords::om>( r.xy() ) );
        const auto buffer = data.str();
        restored->unserialize_view( json_loader::from_string( buffer.substr( buffer.find( '{' ) ) ).get_object() );
        CHECK( restored->seen( cell.local ) == om_vision_level::full );
        CHECK( restored->seen( overmap_buffer.get_existing_om_global( hidden ).local ) == om_vision_level::unseen );
    }
    SECTION( "known stairs share terrain but only the player changing floors receives a note" ) {
        guest.setID( character_id( 73148 ) );
        const auto p = guest.pos_abs_omt();
        const auto before = p + tripoint::below;
        const auto source = overmap_buffer.ter( before );
        const auto dest = overmap_buffer.ter( p );
        const auto original = overmap_buffer.seen( before );
        const auto note = overmap_buffer.note( p );
        const int range = guest.overmap_modified_sight_range( g->light_level( guest.posz() ) );
        std::map<tripoint_abs_omt, om_vision_level> levels;
        for( const auto &tile : points_in_radius( p, std::max( range, 40 ) ) ) {
            levels[tile] = overmap_buffer.seen( tile );
        }
        levels[before] = original;
        const on_out_of_scope restore( [&] {
            overmap_buffer.ter_set( before, source );
            overmap_buffer.ter_set( p, dest );
            for( const auto &[tile, level] : levels ) {
                const auto cell = overmap_buffer.get_existing_om_global( tile );
                if( cell.om && overmap_buffer.seen( tile ) != level ) {
                    cell.om->set_seen( cell.local, level, true );
                }
            }
        } );
        const oter_type_str_id stairs( "exo_safehouse_stone_0" );
        REQUIRE( stairs.is_valid() );
        overmap_buffer.ter_set( before, stairs->get_first() );
        overmap_buffer.ter_set( p, oter_str_id( "field" ).id() );
        server.join_survey( { before } );
        const auto read = [&]( const std::string &packet ) {
            server.next_request = {};
            inventory_snapshot next;
            REQUIRE( next.read( server.handle( guest, here, packet ) ) );
            return next;
        };
        auto settings = read( "open" );
        settings.set_note_rule( "@stairs", 1 );
        REQUIRE( read( settings.pending ).stair_notes );
        server.last_sight = before;
        server.share_sight( guest );
        REQUIRE( overmap_buffer.seen( p ) == om_vision_level::full );
        auto panel = read( "open" );
        REQUIRE( panel.atlas.count( p ) );
        CHECK( fp3d_map::marker_symbol( panel.atlas.at( p ).note_text ) == ">" );
        CHECK( overmap_buffer.note( p ) == note );
        inventory_session restored;
        restored.join_survey( {} );
        restored.restore_markers( guest, {} );
        CHECK( restored.markers.count( p ) );
        panel.note( p, "keep" );
        REQUIRE( read( panel.pending ).feedback.empty() );
        server.last_sight = before;
        server.share_sight( guest );
        CHECK( read( "open" ).atlas.at( p ).note == "keep" );
        CHECK_FALSE( host.maybe_get_value( "fp3d_auto_stairs" ) );
    }
    SECTION( "automatic map notes require personal discovery and never replace a manual marker" ) {
        guest.setID( character_id( 73148 ) );
        const auto p = guest.pos_abs_omt();
        const auto extra = overmap_buffer.extra( p );
        const on_out_of_scope reset( [&] {
            overmap_buffer.delete_extra( p );
            if( extra.is_valid() && !extra.is_null() ) {
                overmap_buffer.add_extra( p, extra );
            }
        } );
        overmap_buffer.add_extra( p, map_extra_id( "mx_crater" ) );
        const auto send = [&]( const std::string &packet ) {
            server.next_request = {};
            inventory_snapshot next;
            REQUIRE( next.read( server.handle( guest, here, packet, { p } ) ) );
            return next;
        };
        auto before = send( "open" );
        CHECK( before.note_rules.empty() );
        before.set_note_rule( "", 1 );
        auto enabled = send( before.pending );
        CHECK( enabled.auto_notes );
        CHECK( enabled.atlas.at( p ).note.empty() );
        server.discover_extra( guest, p );
        auto found = send( "open" );
        REQUIRE( found.note_rules.count( "mx_crater" ) );
        CHECK_FALSE( found.atlas.at( p ).note.empty() );
        found.set_note_rule( "mx_crater", 2 );
        auto green = send( found.pending );
        CHECK( fp3d_map::marker_color_index( green.atlas.at( p ).note_text ) == 2 );
        inventory_session reconnect;
        reconnect.restore_markers( guest, { p } );
        CHECK( reconnect.markers.count( p ) );
        green.set_note_rule( "mx_crater", 2, "坑" );
        auto marked = send( green.pending );
        CHECK( marked.note_symbols.at( "mx_crater" ) == "坑" );
        CHECK( fp3d_map::marker_symbol( marked.atlas.at( p ).note_text ) == "坑" );
        CHECK( marked.atlas.at( p ).note == green.atlas.at( p ).note );
        marked.set_note_rule( "mx_crater", 3, "XX" );
        auto rejected = send( marked.pending );
        CHECK_FALSE( rejected.feedback.empty() );
        CHECK( rejected.note_rules.at( "mx_crater" ) == 2 );
        CHECK( rejected.note_symbols.at( "mx_crater" ) == "坑" );
        rejected.set_note_rule( "mx_crater", -1 );
        auto disabled = send( rejected.pending );
        CHECK( disabled.atlas.at( p ).note.empty() );
        CHECK( server.markers.empty() );
        disabled.note( p, "my note" );
        auto custom = send( disabled.pending );
        custom.set_note_rule( "mx_crater", 1 );
        auto kept = send( custom.pending );
        CHECK( kept.atlas.at( p ).note == "my note" );
        kept.note( p, "" );
        auto erased = send( kept.pending );
        CHECK( erased.atlas.at( p ).note.empty() );
        reconnect.restore_markers( guest, { p } );
        CHECK( reconnect.markers.empty() );
        CHECK_FALSE( host.maybe_get_value( "fp3d_auto_extras" ) );
    }
    SECTION( "shared zone editor binds visible corners and rejects stale previews" ) {
        guest.setID( character_id( 73148 ) );
        auto &zones = zone_manager::get_manager();
        zones.clear();
        const on_out_of_scope cleanup( [&] { zones.clear(); } );
        const auto origin = guest.pos_abs();
        const faction_id allies( "your_followers" );
        const zone_type_id type( "LOOT_UNSORTED" );
        here.build_map_cache( 0 );
        here.update_visibility_cache( 0 );
        const auto submit = [&]( const std::string &request ) {
            server.next_request = {};
            inventory_snapshot result;
            REQUIRE_FALSE( request.empty() );
            REQUIRE( result.read( server.handle( guest, here, request ) ) );
            return result;
        };
        auto start = submit( "open" );
        start.edit_zone( -1 );
        auto edit = submit( start.pending );
        REQUIRE( edit.editing_zone );
        auto &choice = *edit.editing_zone;
        choice.type = type.str();
        choice.name = "营地物资";
        choice.bounds = { 0, 0, 1, 0 };
        SECTION( "create, reload, rename, resize and remove" ) {
            edit.save_zone();
            auto added = submit( edit.pending );
            REQUIRE( added.zone_names.size() == 1 );
            CHECK( zones.has( type, origin, allies ) );
            CHECK( zones.has( type, origin + point::east, allies ) );
            std::ostringstream stored;
            JsonOut out( stored );
            zones.serialize( out );
            zones.clear();
            zones.deserialize( json_loader::from_string( stored.str() ) );
            zones.cache_data();
            REQUIRE( zones.has( type, origin, allies ) );
            added.edit_zone( 0 );
            auto change = submit( added.pending );
            REQUIRE( change.editing_zone );
            CHECK( change.editing_zone->name == choice.name );
            change.editing_zone->bounds = { 0, 0, 0, 0 };
            change.editing_zone->name = "new";
            change.save_zone();
            auto changed = submit( change.pending );
            REQUIRE( changed.zone_names.size() == 1 );
            CHECK( changed.zone_names[0].find( "new" ) != std::string::npos );
            CHECK_FALSE( zones.has( type, origin + point::east, allies ) );
            changed.edit_zone( 0 );
            auto last = submit( changed.pending );
            REQUIRE( last.editing_zone );
            last.save_zone( true );
            const auto removed = submit( last.pending );
            CHECK( removed.zone_names.empty() );
            CHECK_FALSE( zones.has( type, origin, allies ) );
        }
        SECTION( "outside preview" ) {
            choice.bounds[2] = 1000000;
        }
        SECTION( "a farm cannot borrow an unoffered seed" ) {
            choice.type = "FARM_PLOT";
            choice.options.selection = "seed_wheat";
        }
        SECTION( "a blueprint cannot choose an unavailable group" ) {
            choice.type = "CONSTRUCTION_BLUEPRINT";
            choice.options.selection = "no_such_project";
        }
        SECTION( "an unload threshold must be positive" ) {
            choice.type = "UNLOAD_ALL";
            choice.options.threshold = 0;
        }
        SECTION( "a custom filter must respect the native input limit" ) {
            choice.type = "LOOT_CUSTOM";
            choice.options.selection.assign( 257, 'x' );
        }
        SECTION( "viewer moved" ) {
            guest.setpos( here, guest.pos_bub( here ) + point::east );
        }
        if( !edit.pending.empty() ) {
            // Replay the original create after removal. It cannot recreate the zone.
            CHECK( submit( edit.pending ).zone_names.empty() );
        } else {
            edit.save_zone();
            const auto rejected = submit( edit.pending );
            CHECK_FALSE( rejected.feedback.empty() );
            CHECK( rejected.zone_names.empty() );
        }
    }
    SECTION( "diary saves only the guest's history and rejects stale edits after reconnect" ) {
        guest.setID( character_id( 73148 ) );
        guest.set_value( "fp3d_kill_mon_zombie", 7 );
        guest.set_skill_level( skill_id( "survival" ), 3 );
        peer_view ui;
        ui.inventory = std::make_shared<inventory_snapshot>();
        auto &live = *ui.inventory;
        REQUIRE( live.read( server.handle( guest, here, "open" ) ) );
        ui.menu = fp3d_modern_ui::open_peer_inventory( ui.inventory );
        const auto send = [&]( const std::string &op, int index, const std::string &text = "" ) {
            live.request_diary( op, index, text );
            REQUIRE_FALSE( live.pending.empty() );
            server.next_diary = {};
            const auto reply = server.handle( guest, here, live.pending );
            live.pending.clear();
            REQUIRE( reply.find( "diary:" ) == 0 );
            ui.receive_inventory( reply );
            REQUIRE( live.diary_received == live.diary_request );
            REQUIRE( live.diary_error.empty() );
            REQUIRE( live.diary_entry );
            CHECK_FALSE( live.read_diary( reply ) );
        };
        send( "read", -1 );
        REQUIRE( live.diary_entry->count == 0 );
        send( "new", -1, "第一天\n100% ready" );
        CHECK( live.diary_entry->text == "第一天\n100% ready" );
        CHECK_FALSE( live.diary_entry->heading.empty() );
        CHECK_FALSE( live.diary_entry->changes.empty() );
        REQUIRE( guest.maybe_get_value( "fp3d_guest_diary" ) );
        const auto data = json_loader::from_string( guest.maybe_get_value( "fp3d_guest_diary" )->str() ).get_object();
        data.allow_omitted_members();
        const auto book = data.get_object( "book" );
        book.allow_omitted_members();
        const auto page = book.get_array( "pages" ).get_object( 0 );
        page.allow_omitted_members();
        CHECK( page.get_object( "kills" ).get_int( "mon_zombie" ) == 7 );
        const auto skills = page.get_object( "skillsL" );
        skills.allow_omitted_members();
        CHECK( skills.get_int( "survival" ) == 3 );
        inventory_session reconnect;
        inventory_snapshot second;
        REQUIRE( second.read( reconnect.handle( guest, here, "open" ) ) );
        second.request_diary( "read", -1 );
        REQUIRE( second.read_diary( reconnect.handle( guest, here, second.pending ) ) );
        second.pending.clear();
        REQUIRE( second.diary_entry );
        CHECK( second.diary_entry->text == live.diary_entry->text );
        second.request_diary( "delete", 0 );
        send( "edit", 0, "edited" );
        reconnect.next_diary = {};
        REQUIRE( second.read_diary( reconnect.handle( guest, here, second.pending ) ) );
        CHECK_FALSE( second.diary_error.empty() );
        guest.set_skill_level( skill_id( "survival" ), 5 );
        send( "new", -1, "today" );
        CHECK( live.diary_entry->count == 2 );
        CHECK_FALSE( live.diary_entry->changes.empty() );
        send( "read", 0 );
        CHECK( live.diary_entry->text == "edited" );
        guest_diary_export job;
        auto now = guest_diary_export::clock::now();
        const auto fetch = [&] {
            now += std::chrono::milliseconds( 150 );
            job.update( live, now );
            REQUIRE_FALSE( live.pending.empty() );
            server.next_diary = {};
            const auto reply = server.handle( guest, here, live.pending );
            live.pending.clear();
            ui.receive_inventory( reply );
            job.update( live, now );
        };
        job.start( live, now );
        fetch();
        CHECK( job.active() );
        CHECK( job.saved_path.empty() );
        fetch();
        REQUIRE_FALSE( job.active() );
        REQUIRE_FALSE( job.saved_path.empty() );
        const auto exported = read_entire_file( job.saved_path );
        CHECK( exported.find( "edited" ) < exported.find( "today" ) );
        CHECK( exported.find( "today" ) != std::string::npos );
        CHECK( exported.find( live.diary_entry->heading ) != std::string::npos );
        CHECK( remove_file( job.saved_path ) );
        job.start( live, now );
        fetch();
        send( "edit", 0, "edited again" );
        fetch();
        CHECK_FALSE( job.active() );
        CHECK( job.saved_path.empty() );
        CHECK_FALSE( job.status.empty() );
        send( "delete", 0 );
        CHECK( live.diary_entry->text == "today" );
        send( "delete", 0 );
        CHECK( live.diary_entry->count == 0 );
        CHECK( live.diary_entry->index == -1 );
        CHECK_FALSE( host.maybe_get_value( "fp3d_guest_diary" ) );
    }
    SECTION( "skill gains refresh while keeping the full description" ) {
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        const auto before = menu.profile.skills;
        guest.set_skill_level( skill_id( "survival" ), 5 );
        REQUIRE( menu.read_health( server.handle( guest, here, "health:0" ) ) );
        REQUIRE( before.size() == menu.profile.skills.size() );
        bool changed = false;
        for( size_t i = 0; i < before.size(); ++i ) {
            const auto &now = menu.profile.skills[i];
            CHECK( now.description == before[i].description );
            if( now.practical != before[i].practical ) {
                CHECK( now.practical == 5 );
                changed = true;
            }
        }
        CHECK( changed );
    }
    SECTION( "skills work in either direction and never bleed back to the host" ) {
        const int skill = GENERATE( 0, 5 );
        const skill_id survival( "survival" );
        host.set_skill_level( survival, 5 - skill );
        host.set_knowledge_level( survival, 5 - skill );
        guest.set_skill_level( survival, skill );
        guest.set_knowledge_level( survival, skill );
        item fruit( itype_id( "apple" ) );
        fruit.set_flag( flag_id( "HIDDEN_POISON" ) );
        guest.set_wielded_item( fruit );
        const auto local = fruit.tname();
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.view.entries.size() == 1 );
        const auto &label = menu.view.entries.front().name;
        CHECK( ( label.find( "poisonous" ) != std::string::npos ) == ( skill == 5 ) );
        CHECK( fruit.tname() == local );
        CHECK( label != remove_color_tags( local ) );
    }
    SECTION( "use menu runs a reversible action only on the selected guest weapon" ) {
        guest.set_wielded_item( item( itype_id( "baton" ) ) );
        host.set_wielded_item( item( itype_id( "baton" ) ) );
        guest.get_wielded_item()->realtime_item_id = 73146;
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        const auto send = [&]( const std::string &request ) {
            inventory_snapshot reply;
            server.next_request = {};
            REQUIRE( reply.read( server.handle( guest, here, request ) ) );
            return reply;
        };
        for( const auto &expected : { "baton-extended", "baton" } ) {
            REQUIRE( menu.details.size() == 1 );
            menu.request( 0, "use_options" );
            auto choices = send( menu.pending );
            CAPTURE( menu.pending, choices.feedback, choices.use_index.has_value() );
            REQUIRE( choices.use_index == 0 );
            REQUIRE( choices.use_choices.size() == 1 );
            const auto &option = choices.use_choices.front();
            REQUIRE( option.enabled );
            REQUIRE( option.method == "mechanical_switch" );
            CHECK_FALSE( option.name.empty() );
            choices.request( *choices.use_index, option.method );
            menu = send( choices.pending );
            REQUIRE( menu.feedback.empty() );
            CHECK( guest.get_wielded_item()->typeId() == itype_id( expected ) );
            CHECK( host.get_wielded_item()->typeId() == itype_id( "baton" ) );
            CHECK_FALSE( send( choices.pending ).feedback.empty() );
            CHECK( guest.get_wielded_item()->typeId() == itype_id( expected ) );
            menu = send( "open" );
        }
    }
    SECTION( "an unpowered light reports a disabled native action" ) {
        guest.set_wielded_item( item( itype_id( "flashlight" ) ) );
        guest.get_wielded_item()->realtime_item_id = 73147;
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        menu.request( 0, "use_options" );
        inventory_snapshot reply;
        server.next_request = {};
        REQUIRE( reply.read( server.handle( guest, here, menu.pending ) ) );
        CAPTURE( menu.pending, reply.feedback );
        REQUIRE( reply.use_index == 0 );
        REQUIRE( reply.use_choices.size() == 1 );
        CHECK_FALSE( reply.use_choices.front().enabled );
        CHECK( reply.use_choices.front().method.empty() );
        CHECK_FALSE( reply.use_choices.front().description.empty() );
        CHECK( reply.use_choices.front().description.find( "Unavailable here" ) == std::string::npos );
    }
    SECTION( "weight, length and volume survive a round trip" ) {
        item bag( itype_id( "duffelbag" ) );
        REQUIRE( bag.get_all_contained_pockets()[0]->insert_item( item( itype_id( "rock" ) ) ).success() );
        REQUIRE( guest.wear_item( bag, false ) );
        const auto local = fp3d_inventory::capture( guest, here, std::nullopt, true );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.size() == 2 );
        REQUIRE( menu.details.front().pockets.size() == 2 );
        for( size_t i : menu.details.front().pockets ) {
            const auto &g = menu.view.groups.at( i );
            const auto &ref = local.groups.at( i );
            CHECK( g.capacity_kg == Approx( ref.capacity_kg ) );
            CHECK( g.used_kg == Approx( ref.used_kg ) );
            CHECK( g.max_length_cm == Approx( ref.max_length_cm ) );
            CHECK( g.capacity_l == Approx( ref.capacity_l ) );
        }
    }
    SECTION( "the next page reaches every id and a stale selection is rejected" ) {
        const auto origin = guest.pos_bub( here );
        const int count = GENERATE( 2047, 2048, 2049, 2055 );
        CAPTURE( count );
        for( int i = 0; i < count; ++i ) {
            item rock( itype_id( "rock" ) );
            rock.set_var( "item_note", std::to_string( i ) );
            // Standalone sessions have no admission_server to allocate stable item ids.
            here.add_item( origin + point( i % 3 - 1, ( i / 3 ) % 3 - 1 ), rock ).realtime_item_id = 90000 + i;
        }
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        if( count <= 2048 ) {
            CHECK_FALSE( menu.more_items );
            CHECK( menu.details.size() == static_cast<size_t>( count ) );
            return;
        }
        REQUIRE( menu.more_items );
        REQUIRE( menu.details.size() == 2048 );
        std::set<std::uint64_t> ids;
        for( const auto &d : menu.details ) {
            ids.insert( d.id );
        }
        menu.request( 0, "pickup" );
        const auto stale = std::exchange( menu.pending, std::string() );
        menu.turn_page( true );
        server.next_request = {};
        inventory_snapshot next;
        REQUIRE( next.read( server.handle( guest, here, menu.pending ) ) );
        CHECK( next.feedback.empty() );
        CHECK( next.item_page == 1 );
        CHECK_FALSE( next.more_items );
        for( const auto &d : next.details ) {
            ids.insert( d.id );
        }
        CHECK( ids.size() == static_cast<size_t>( count ) );
        next.turn_page( false );
        server.next_request = {};
        inventory_snapshot first;
        REQUIRE( first.read( server.handle( guest, here, next.pending ) ) );
        REQUIRE( first.details.size() == 2048 );
        CHECK( first.details.front().id == menu.details.front().id );
        server.next_request = {};
        inventory_snapshot rejected;
        REQUIRE( rejected.read( server.handle( guest, here, stale ) ) );
        CHECK_FALSE( rejected.feedback.empty() );
        CHECK_FALSE( guest.get_wielded_item() );
    }
    SECTION( "page turns keep the exact selected stacks and permit one combined pickup" ) {
        guest.setID( character_id( 76018 ) );
        item bag( itype_id( "backpack" ) );
        bag.realtime_item_id = 91000;
        REQUIRE( guest.wear_item( bag, false ) );
        const auto origin = guest.pos_bub( here );
        for( int i = 0; i < 2055; ++i ) {
            item rock( itype_id( "rock" ) );
            rock.set_var( "item_note", std::to_string( i ) );
            here.add_item( origin + point( i % 3 - 1, ( i / 3 ) % 3 - 1 ), rock ).realtime_item_id = 92000 + i;
        }
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.more_items );
        const auto first = menu.details.back().id;
        const auto other = menu.details[10].id;
        REQUIRE( first >= 92000 );
        REQUIRE( other >= 92000 );
        const auto turn = [&]( inventory_snapshot &from, inventory_snapshot &to, bool forward,
                               const std::set<size_t> &selection ) {
            from.turn_page( forward, selection );
            REQUIRE_FALSE( from.pending.empty() );
            server.next_request = {};
            REQUIRE( to.read( server.handle( guest, here, from.pending ) ) );
            CHECK( to.feedback.empty() );
            std::set<std::uint64_t> kept;
            for( const auto index : to.page_selection ) {
                kept.insert( to.details.at( index ).id );
            }
            return kept;
        };
        SECTION( "a full selection stays on this page until cleared" ) {
            REQUIRE( menu.details.size() == 2048 );
            std::set<size_t> all;
            for( size_t i = 0; i < menu.details.size(); ++i ) {
                all.insert( i );
            }
            menu.turn_page( true, all );
            server.next_request = {};
            inventory_snapshot full;
            REQUIRE( full.read( server.handle( guest, here, menu.pending ) ) );
            CHECK_FALSE( full.feedback.empty() );
            CHECK( full.page_selection == all );
            CHECK( full.item_page == 0 );
            REQUIRE( full.more_items );
            inventory_snapshot cleared;
            CHECK( turn( full, cleared, true, {} ).empty() );
            CHECK( cleared.item_page == 1 );
            CHECK_FALSE( cleared.more_items );
        }
        SECTION( "keep individual choices across forward and backward turns" ) {
            inventory_snapshot second;
            const auto kept = turn( menu, second, true, { 10, menu.details.size() - 1 } );
            CHECK( kept == std::set<std::uint64_t>{ first, other } );
            REQUIRE( second.item_page == 1 );
            REQUIRE_FALSE( second.more_items );
            const auto last = second.details.back().id;
            REQUIRE_FALSE( kept.count( last ) );
            std::set<size_t> chosen{ second.details.size() - 1 };
            for( const auto i : second.page_selection ) {
                if( second.details[i].id == first ) {
                    chosen.insert( i );
                }
            }
            inventory_snapshot back;
            CHECK( turn( second, back, false, chosen ) == std::set<std::uint64_t>{ first, last } );
            CHECK( back.item_page == 0 );
            CHECK( back.details.size() <= 2048 );
            REQUIRE( back.page_selection.size() == 2 );
            SECTION( "a refresh must not select a replacement or resurrect the deselected row" ) {
                const auto removed = *back.page_selection.begin();
                const auto remaining = back.details[*back.page_selection.rbegin()].id;
                auto loc = server.items.at( removed );
                const auto tile = loc.pos_bub( here );
                loc.remove_item();
                here.add_item( tile, item( itype_id( "rock" ) ) ).realtime_item_id = 99999;
                server.next_items = {};
                REQUIRE( back.read_items( server.handle( guest, here, "items:0" ) ) );
                auto selected = back.page_selection;
                fp3d_inventory::model shown;
                REQUIRE( back.apply_items( shown, selected ) );
                REQUIRE( selected.size() == 1 );
                CHECK( back.details[*selected.begin()].id == remaining );
                inventory_snapshot cleared;
                CHECK( turn( back, cleared, true, {} ).empty() );
                CHECK( server.page_selection.empty() );
            }
            SECTION( "the authority handles both pages in a single pickup" ) {
                back.pickup_many( std::vector<size_t>( back.page_selection.begin(), back.page_selection.end() ) );
                server.next_request = {};
                inventory_snapshot done;
                REQUIRE( done.read( server.handle( guest, here, back.pending ) ) );
                CHECK( done.feedback.empty() );
                CHECK( done.page_selection.empty() );
                std::set<std::uint64_t> moved;
                for( const auto &loc : guest.all_items_loc() ) {
                    if( loc->typeId() == itype_id( "rock" ) ) {
                        moved.insert( loc->realtime_item_id );
                    }
                }
                CHECK( moved == std::set<std::uint64_t>{ first, last } );
                CHECK_FALSE( host.get_wielded_item() );
            }
        }
    }
    SECTION( "opening and unloading keep the chosen pocket and quantity" ) {
        item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
        auto pockets = can.get_all_contained_pockets();
        REQUIRE( pockets.size() == 2 );
        const item sample( itype_id( "test_solid_1ml" ), calendar::turn, 20 );
        REQUIRE( pockets[0]->insert_item( sample ).success() );
        REQUIRE( pockets[0]->seal() );
        REQUIRE( pockets[1]->insert_item( sample ).success() );
        auto loc = here.add_item_or_charges_ret_loc( guest.pos_bub( here ), can );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.size() == 2 );
        REQUIRE( menu.details[0].seals == std::vector<int>{ 1 } );
        REQUIRE( menu.details[0].solids.size() == 1 );
        CHECK( menu.details[0].solids[0].pocket == 2 );
        menu.request( 0, "unseal", 1 );
        server.next_request = {};
        inventory_snapshot opened;
        REQUIRE( opened.read( server.handle( guest, here, menu.pending ) ) );
        REQUIRE( opened.feedback.empty() );
        REQUIRE_FALSE( loc->any_pockets_sealed() );
        REQUIRE( opened.details[0].solids.size() == 2 );
        const bool changed = GENERATE( false, true );
        opened.request( 0, "unload_solids", 1, 7 );
        if( changed ) {
            loc->get_all_contained_pockets()[1]->all_items_top().front()->charges--;
        }
        server.next_request = {};
        inventory_snapshot result;
        REQUIRE( result.read( server.handle( guest, here, opened.pending ) ) );
        CHECK( result.activity_started == !changed );
        if( changed ) {
            CHECK_FALSE( guest.activity );
        } else {
            REQUIRE( guest.activity.id().str() == "ACT_UNLOAD" );
            CHECK( guest.activity.position == 7 );
            CHECK( guest.activity.index == 2 );
            CHECK( realtime::valid_container_unload( guest, guest.activity ) );
        }
    }
}

TEST_CASE( "guest_fixture_actions_bind_the_room_player_and_original_site",
           "[fp3d][guest_parity][mp_job]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_map( 0, 1 );
    clear_avatar();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const restore_on_out_of_scope restore_calendar( calendar::turn );
    const restore_on_out_of_scope restore_temperature( get_weather().forced_temperature );
    calendar::turn += 90_days;
    get_weather().forced_temperature = units::from_celsius( 21 );
    const tripoint_bub_ms tile( 63, 60, 0 );
    host.setpos( here, tile + point::west );
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 81984 ) );
    const auto origin = tile + point::east;
    guest.setpos( here, origin );
    const auto pos = here.get_abs( tile );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    sim.set_room_work_clock( true );
    const on_out_of_scope leave( [&] {
        guest.cancel_activity();
        sim.detach_guest( remote );
    } );
    const auto finish = [&] {
        for( int i = 0; i < 1200 && guest.activity; ++i ) {
            sim.step( std::chrono::milliseconds( 50 ), {} );
        }
        CAPTURE( guest.activity.moves_left );
        REQUIRE_FALSE( guest.activity );
    };
    guest.recalc_sight_limits();
    inventory_session controls;
    const auto select = [&]( int index, int quantity ) {
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        controls.next_request = {};
        const auto reply = controls.handle( guest, here, R"({"verb":"processor_jobs","request":1,"x":)" +
                                           std::to_string( pos.x() ) + R"(,"y":)" +
                                           std::to_string( pos.y() ) + R"(,"z":0})" );
        INFO( reply );
        REQUIRE( reply.find( "heatui:" ) == 0 );
        const auto obj = json_loader::from_string( reply.substr( 7 ) ).get_object();
        obj.allow_omitted_members();
        REQUIRE( obj.get_array( "rows" ).size() > static_cast<size_t>( index ) );
        const auto revision = obj.get_member( "offer" ).get_uint64();
        return R"({"verb":"processor_job","request":2,"offer":)" + std::to_string( revision ) +
               R"(,"row":)" + std::to_string( index ) + R"(,"quantity":)" + std::to_string( quantity ) + "}";
    };
    const auto apply = [&]( const std::string &command ) {
        controls.next_request = {};
        const auto reply = controls.handle( guest, here, command );
        INFO( reply );
        REQUIRE( reply.find( "heatui:" ) == 0 );
        const auto obj = json_loader::from_string( reply.substr( 7 ) ).get_object();
        obj.allow_omitted_members();
        return obj.get_bool( "started" );
    };
    SECTION( "vat loads use the selected amount and the changed site rejects confirmation" ) {
        const bool compost = GENERATE( false, true );
        const furn_str_id fixture( compost ? "f_compost_empty" : "f_fvat_empty" );
        here.furn_set( tile, fixture );
        item jug( itype_id( "jug_plastic" ) );
        const itype_id input( compost ? "fermentable_liquid_mixture" : "brew_mead" );
        REQUIRE( jug.put_in( item( input, calendar::turn, 6 ), pocket_type::CONTAINER ).success() );
        guest.set_wielded_item( jug );
        const auto stale = select( 0, 3 );
        here.furn_set( tile, furn_str_id( "f_null" ) );
        REQUIRE_FALSE( apply( stale ) );
        here.furn_set( tile, fixture );
        REQUIRE_FALSE( apply( select( 0, 7 ) ) );
        REQUIRE( apply( select( 1, 3 ) ) );
        REQUIRE( guest.activity.id().str() == "ACT_REALTIME_VAT" );
        REQUIRE( guest.activity.values.size() == 4 );
        CHECK( guest.activity.values[0] == 3 );
        CHECK( guest.activity.values[3] == 1 );
        const auto liquid = guest.activity.targets.front();
        REQUIRE( liquid );
        CHECK_FALSE( host.activity );
        finish();
        REQUIRE( liquid );
        CAPTURE( compost, liquid->charges, liquid->made_of( phase_id::LIQUID ), here.furn( tile ).id().str() );
        REQUIRE( here.i_at( tile ).size() == 1 );
        CHECK( liquid->charges == 3 );
        CHECK( here.i_at( tile ).begin()->charges == 3 );
        auto &batch = here.i_at( tile ).only_item();
        batch.set_age( compost ? batch.composting_time() : batch.brewing_time() );
        REQUIRE( apply( select( 0, 1 ) ) );
        REQUIRE( guest.activity );
        finish();
        REQUIRE( here.i_at( tile ).size() == 1 );
        auto &product = here.i_at( tile ).only_item();
        REQUIRE( product.typeId() == itype_id( compost ? "fermented_fertilizer_liquid" : "plain_mead" ) );
        REQUIRE( product.charges == 3 );
        guest.set_wielded_item( item( itype_id( "jug_plastic" ) ) );
        guest.get_wielded_item()->realtime_item_id = 10109999;
        const auto browse = R"({"verb":"browse","x":)" + std::to_string( pos.x() ) +
                            R"(,"y":)" + std::to_string( pos.y() ) + R"(,"z":0})";
        controls.next_request = {};
        inventory_snapshot menu;
        REQUIRE( menu.read( controls.handle( guest, here, browse ) ) );
        REQUIRE( menu.details.at( 0 ).supplies.size() == 1 );
        menu.request( 0, "draw_supply", 0, 2 );
        controls.next_request = {};
        REQUIRE_FALSE( controls.handle( guest, here, menu.pending ).empty() );
        REQUIRE( guest.activity );
        finish();
        REQUIRE( here.i_at( tile ).size() == 1 );
        CHECK( here.i_at( tile ).only_item().charges == 1 );
    }
    SECTION( "dropping a bag and its contents moves the whole tree once" ) {
        item bag( itype_id( "backpack" ) );
        REQUIRE( bag.put_in( item( itype_id( "rock" ) ), pocket_type::CONTAINER ).success() );
        REQUIRE( guest.wear_item( bag, false ) );
        guest.set_wielded_item( item( itype_id( "hammer" ) ) );
        // The isolated session has no admission server to assign stack identities.
        std::uint64_t id = 91000;
        for( auto &entry : fp3d_inventory::capture( guest, here, std::nullopt, true ).entries ) {
            if( !entry.nearby ) {
                entry.location->realtime_item_id = ++id;
            }
        }
        inventory_snapshot menu;
        REQUIRE( menu.read( controls.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.size() == 3 );
        const bool stale = GENERATE( false, true );
        if( stale ) {
            ++menu.details[2].id;
        }
        menu.request( 0, "drop_many", -1, -1, { 0, 1, 2 } );
        controls.next_request = {};
        inventory_snapshot after;
        REQUIRE( after.read( controls.handle( guest, here, menu.pending ) ) );
        CAPTURE( menu.pending, after.feedback );
        CHECK( after.feedback.empty() == !stale );
        CHECK( guest.is_wearing( itype_id( "backpack" ) ) == stale );
        CHECK( static_cast<bool>( guest.get_wielded_item() ) == stale );
        CHECK( here.i_at( origin ).size() == ( stale ? 0 : 2 ) );
    }
    SECTION( "drop worn equipment preserves the contents and cannot be replayed" ) {
        item bag( itype_id( "backpack" ) );
        REQUIRE( bag.put_in( item( itype_id( "rock" ) ), pocket_type::CONTAINER ).success() );
        REQUIRE( guest.wear_item( bag, false ) );
        inventory_snapshot menu;
        REQUIRE( menu.read( controls.handle( guest, here, "open" ) ) );
        REQUIRE( !menu.details.empty() );
        REQUIRE( menu.details[0].worn );
        REQUIRE( menu.details[0].permissions & 4 );
        menu.request( 0, "drop", 1 );
        controls.next_request = {};
        inventory_snapshot after;
        REQUIRE( after.read( controls.handle( guest, here, menu.pending ) ) );
        CHECK( after.feedback.empty() );
        CHECK_FALSE( guest.is_wearing( itype_id( "backpack" ) ) );
        controls.next_request = {};
        controls.handle( guest, here, menu.pending );
        REQUIRE( here.i_at( origin ).size() == 1 );
        REQUIRE( here.i_at( origin ).only_item().typeId() == itype_id( "backpack" ) );
        CHECK( !here.i_at( origin ).only_item().empty() );
    }
    SECTION( "a replaced workbench cannot accept an old craft request" ) {
        here.furn_set( tile, furn_str_id( "f_workbench" ) );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto request = R"({"verb":"browse","workbench":true,"x":)" + std::to_string( pos.x() ) +
                             R"(,"y":)" + std::to_string( pos.y() ) + R"(,"z":0})";
        inventory_snapshot menu;
        REQUIRE( menu.read( controls.handle( guest, here, request ) ) );
        REQUIRE_FALSE( controls.workbench.empty() );
        here.furn_set( tile, furn_str_id( "f_null" ) );
        here.furn_set( tile, furn_str_id( "f_workbench" ) );
        controls.next_request = {};
        inventory_snapshot stale;
        REQUIRE( stale.read( controls.handle( guest, here, R"({"verb":"craft","id":"rag","batch":1,"revision":)" +
                                              std::to_string( menu.revision ) + "}" ) ) );
        CHECK( stale.feedback == fp3d_ui::text( "Workbench changed. Select it again.", "工作台已变化，请重新选择。" ) );
        CHECK_FALSE( guest.activity );
    }
    SECTION( "guest kills belong to this character and survive a new inventory session" ) {
        auto &target = spawn_test_monster( "mon_zombie", origin + point::east );
        target.die( &here, &guest );
        CHECK_FALSE( host.maybe_get_value( "fp3d_kill_mon_zombie" ) );
        for( int i = 0; i < 2; ++i ) {
            inventory_session fresh;
            inventory_snapshot menu;
            REQUIRE( menu.read( fresh.handle( guest, here, "open" ) ) );
            CHECK( menu.kills["mon_zombie"] == 1 );
        }
    }
    SECTION( "maple starts only on the guest" ) {
        here.ter_set( tile, ter_id( "t_tree_maple" ) );
        for( const char *id : { "tree_spile", "hand_drill", "hammer" } ) {
            here.add_item( origin, item( itype_id( id ) ) );
        }
        REQUIRE( apply( select( 0, 1 ) ) );
        CHECK( guest.activity.id().str() == "ACT_REALTIME_MAPLE" );
        CHECK_FALSE( host.activity );
        finish();
        CHECK( here.ter( tile ).id().str() == "t_tree_maple_tapped" );
    }
    SECTION( "the chosen solid stack is unloaded by the guest simulation" ) {
        item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
        for( auto *pocket : can.get_all_contained_pockets() ) {
            REQUIRE( pocket->insert_item( item( itype_id( "test_solid_1ml" ), calendar::turn, 20 ) ).success() );
        }
        const auto loc = here.add_item_or_charges_ret_loc( origin, can );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        inventory_snapshot menu;
        REQUIRE( menu.read( controls.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.at( 0 ).solids.size() == 2 );
        menu.request( 0, "unload_solids", 1, 7 );
        controls.next_request = {};
        REQUIRE_FALSE( controls.handle( guest, here, menu.pending ).empty() );
        REQUIRE( guest.activity.id().str() == "ACT_UNLOAD" );
        finish();
        REQUIRE( loc );
        const auto pockets = loc->get_all_contained_pockets();
        CHECK( pockets.at( 0 )->all_items_top().front()->charges == 20 );
        CHECK( pockets.at( 1 )->all_items_top().front()->charges == 13 );
    }
    SECTION( "networked vending debits once and only the guest" ) {
        here.furn_set( tile, furn_str_id( "f_vending_c_networked" ) );
        const item apple( itype_id( "apple" ) );
        here.add_item( tile, apple );
        guest.cash = 100000;
        const int balance = host.cash;
        const auto command = select( 0, 1 );
        REQUIRE( apply( command ) );
        CHECK_FALSE( apply( command ) );
        CHECK( guest.cash == 100000 - apple.price( false ) );
        CHECK( host.cash == balance );
        CHECK( here.i_at( tile ).empty() );
    }
    SECTION( "drying grain binds the original stack" ) {
        here.ter_set( tile, ter_id( "t_grass" ) );
        here.furn_set( tile, furn_str_id( "f_stook_empty" ) );
        here.add_item( tile, item( itype_id( "wheat_stalks" ) ) );
        REQUIRE( apply( select( 0, 1 ) ) );
        CHECK( here.furn( tile ).id().str() == "f_stook_full" );
    }
    SECTION( "an elevator changes only the guest floor" ) {
        const auto omt = project_to<coords::omt>( pos );
        const tripoint_abs_omt above( omt.xy(), 1 );
        const auto lower = overmap_buffer.ter( omt );
        const auto upper = overmap_buffer.ter( above );
        on_out_of_scope restore( [&] {
            overmap_buffer.ter_set( omt, lower );
            overmap_buffer.ter_set( above, upper );
        } );
        overmap_buffer.ter_set( omt, oter_id( "field" ) );
        overmap_buffer.ter_set( above, oter_id( "field" ) );
        for( int z : { 0, 1 } ) {
            here.ter_set( tripoint_bub_ms( origin.xy(), z ), ter_id( "t_elevator" ) );
            here.ter_set( tripoint_bub_ms( tile.xy(), z ), ter_id( "t_elevator_control" ) );
        }
        const auto previous = host.pos_abs();
        REQUIRE( apply( select( 0, 1 ) ) );
        CHECK( guest.posz() == 1 );
        CHECK( host.pos_abs() == previous );
        CHECK( here.get_abs_sub().z() == 0 );
        sim.step( std::chrono::milliseconds( 50 ), {} );
        CHECK( guest.posz() == 1 );
    }
}

TEST_CASE( "guest_deployment_uses_the_offered_item_and_visible_site", "[mp_deploy]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 76020 ) );
    const int scenario = GENERATE( 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 );
    CAPTURE( scenario );
    const bool ledge = scenario >= 11;
    const tripoint_bub_ms feet( 62, 60, ledge ? 2 : 0 );
    const auto east = feet + point::east;
    const auto middle = east + tripoint::below;
    const auto landing = middle + tripoint::below;
    const on_out_of_scope restore_ledge( [&] {
        if( ledge ) {
            here.ter_set( feet, ter_str_id( "t_open_air" ) );
            here.ter_set( middle, ter_str_id( "t_open_air" ) );
            here.furn_set( east, furn_str_id::NULL_ID() );
            here.furn_set( landing, furn_str_id::NULL_ID() );
        }
    } );
    if( ledge ) {
        here.ter_set( feet, ter_str_id( "t_floor" ) );
        REQUIRE( here.is_open_air( east ) );
        REQUIRE( here.is_open_air( middle ) );
    }
    guest.setpos( here, feet );
    guest.recalc_sight_limits();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 58, 63, 0 ) );
    realtime::native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), realtime::player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( realtime::player_id{ 2 }, guest, 0 ) );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    const bool appliance = scenario == 1 || scenario == 2;
    const bool ground = scenario == 2 || scenario == 10;
    const bool spill = scenario >= 8 && !ledge;
    if( spill ) {
        auto &water = here.add_item( east, item( itype_id( "water" ), calendar::turn, 4 ) );
        water.set_item_temperature( units::from_kelvin( 295 ) );
        REQUIRE( here.terrain_moppable( east ) );
        if( scenario == 8 ) {
            host.set_wielded_item( item( itype_id( "mop" ) ) );
        } else {
            here.add_item( feet, item( itype_id( "mop" ) ) );
        }
    }
    const itype_id type( appliance ? "apartment_fridge" : "432gal_drum_rubber" );
    const std::string method = appliance ? "deploy_appliance" : "deploy_furn";
    item kit( type );
    kit.realtime_item_id = 99710;
    if( ground ) {
        here.add_item( east, kit ).realtime_item_id = kit.realtime_item_id;
    } else {
        guest.set_wielded_item( kit );
    }
    here.build_map_cache( feet.z(), true );
    here.update_visibility_cache( feet.z() );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    const auto row = std::find_if( panel.details.begin(), panel.details.end(), [&]( const auto &entry ) {
        return entry.sprite == type.str();
    } );
    REQUIRE( row != panel.details.end() );
    const auto index = static_cast<size_t>( row - panel.details.begin() );
    panel.request( index, "use_options" );
    inventory_snapshot options;
    server.next_request = {};
    REQUIRE( options.read( server.handle( guest, here, panel.pending ) ) );
    REQUIRE( options.feedback.empty() );
    REQUIRE( options.use_index == index );
    REQUIRE( options.deployments.count( method ) );
    auto &menu = options.deployments.at( method );
    REQUIRE( menu.sites.size() == ( ground ? 1 : 8 ) );
    const auto it = std::find_if( menu.sites.begin(), menu.sites.end(), []( const auto &entry ) {
        return entry.first.find( "(+1, +0)" ) != std::string::npos;
    } );
    REQUIRE( it != menu.sites.end() );
    const auto slot = static_cast<int>( it - menu.sites.begin() );
    REQUIRE( it->second == ( ledge ? 2 : 0 ) );
    if( scenario == 12 ) {
        // The selected cell is unchanged, but a new floor now interrupts the fall.
        here.ter_set( middle, ter_str_id( "t_floor" ) );
        here.build_map_cache( feet.z(), true );
    } else if( scenario == 13 ) {
        it->second = 0;
    } else if( scenario == 3 ) {
        here.ter_set( east, ter_str_id( "t_dirt" ) == here.ter( east ).id() ?
                      ter_str_id( "t_floor" ) : ter_str_id( "t_dirt" ) );
    } else if( scenario == 4 ) {
        guest.setpos( here, feet + point::south );
    } else if( scenario == 5 ) {
        guest.set_wielded_item( item( type ) );
        guest.get_wielded_item()->realtime_item_id = 99711;
    } else if( scenario == 6 ) {
        it->second = 2;
    } else if( scenario == 7 ) {
        host.setpos( here, east );
    }
    options.request( index, method, slot );
    REQUIRE_FALSE( options.pending.empty() );
    const int before = guest.get_moves();
    const int host_moves = host.get_moves();
    inventory_snapshot result;
    server.next_request = {};
    REQUIRE( result.read( server.handle( guest, here, options.pending ) ) );
    const bool placed = scenario < 3 || ( scenario >= 9 && scenario <= 11 );
    CAPTURE( result.feedback );
    CHECK( result.feedback.empty() == placed );
    CHECK( guest.get_moves() == before - ( placed ? to_moves<int>( spill ? 17_seconds : 2_seconds ) : 0 ) );
    CHECK( host.get_moves() == host_moves );
    CHECK( static_cast<bool>( host.get_wielded_item() ) == ( scenario == 8 ) );
    CHECK( static_cast<bool>( guest.get_wielded_item() ) == !placed );
    CHECK( here.i_at( east ).empty() == ( scenario != 8 ) );
    CHECK( here.veh_at( east ).has_value() == ( placed && appliance ) );
    CHECK( ( here.furn( east ).id() == furn_str_id( "f_432gal_drum_rubber" ) ) ==
           ( placed && !appliance ) );
    CHECK( result.deployments.empty() );
    if( ledge ) {
        CHECK_FALSE( here.has_furn( landing ) );
        here.process_falling();
        CHECK_FALSE( here.has_furn( east ) );
        CHECK_FALSE( here.has_furn( middle ) );
        CHECK( ( here.furn( landing ).id() == furn_str_id( "f_432gal_drum_rubber" ) ) == placed );
    }
}

TEST_CASE( "guest_large_selection_keeps_all_stack_checks_beyond_a_short_command",
           "[mp_page_selection][place_nearby]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    avatar guest;
    clear_character( guest );
    guest.setID( character_id( 76019 ) );
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto end = feet + point::east;
    guest.setpos( here, feet );
    guest.recalc_sight_limits();
    auto &host = get_avatar();
    host.setpos( here, feet + point( -4, 3 ) );
    realtime::native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                            get_timed_events(), get_scent(), realtime::player_id{ 1 }, 30 );
    REQUIRE( sim.attach_guest( realtime::player_id{ 2 }, guest, 0 ) );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    constexpr int count = 480;
    for( int i = 0; i < count; ++i ) {
        item stone( itype_id( "rock" ) );
        stone.set_var( "item_note", std::to_string( i ) );
        here.add_item( feet, stone ).realtime_item_id = 1000000000000000000ULL + i;
    }
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot panel;
    REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( panel.details.size() == count );
    REQUIRE( guest_sees_tile( guest, here.get_abs( end ) ) );
    REQUIRE( realtime_transfer_reachable( server.items.front(), guest ) );
    const auto target = std::find_if( panel.placements.begin(), panel.placements.end(),
    [&]( const auto &tile ) { return tile.position == here.get_abs( end ) && !tile.cargo; } );
    REQUIRE( target != panel.placements.end() );
    std::vector<size_t> rows;
    for( size_t i = 0; i < panel.details.size(); ++i ) {
        rows.push_back( i );
    }
    const bool stale = GENERATE( true, false );
    if( stale ) {
        ++panel.details.back().id;
    }
    panel.request( 0, "place", target - panel.placements.begin(), 0, rows );
    REQUIRE( panel.pending.size() > 12288 );
    server.next_request = {};
    inventory_snapshot result;
    REQUIRE( result.read( server.handle( guest, here, panel.pending ) ) );
    CHECK( result.feedback.empty() == !stale );
    CHECK( here.i_at( feet ).size() == ( stale ? count : 0 ) );
    CHECK( here.i_at( end ).size() == ( stale ? 0 : count ) );
}

TEST_CASE( "guest_placement_binds_the_displayed_stack_and_diagonal_tile", "[fp3d][place_nearby]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto diagonal = feet + point( 1, -1 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, feet );
    item rounds( itype_id( "9mm" ), calendar::turn, 10 );
    // The admission server assigns persistent IDs in a live room.
    rounds.realtime_item_id = 98123;
    guest.set_wielded_item( rounds );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    guest.recalc_sight_limits();
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    inventory_session server;
    inventory_snapshot menu;
    REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
    REQUIRE( menu.details.size() == 1 );
    REQUIRE( menu.feet == guest.pos_abs() );
    CHECK( menu.ground_sprite == here.ter( feet ).id().str() );
    SECTION( "aggregate ground tab uses the guest's own tile, not the host's" ) {
        const auto ground = std::find_if( menu.placements.begin(), menu.placements.end(),
        [&]( const auto &tile ) { return !tile.cargo && tile.position == menu.feet; } );
        REQUIRE( ground != menu.placements.end() );
        menu.request( 0, "place", static_cast<int>( ground - menu.placements.begin() ), 3 );
        REQUIRE_FALSE( menu.pending.empty() );
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, menu.pending ) ) );
        REQUIRE( reply.feedback.empty() );
        REQUIRE( here.i_at( feet ).size() == 1 );
        CHECK( here.i_at( feet ).begin()->charges == 3 );
        REQUIRE( guest.get_wielded_item() );
        CHECK( guest.get_wielded_item()->charges == 7 );
        return;
    }
    const auto found = std::find_if( menu.placements.begin(), menu.placements.end(),
    [&]( const auto &tile ) { return tile.position == here.get_abs( diagonal ); } );
    REQUIRE( found != menu.placements.end() );
    menu.request( 0, "place", static_cast<int>( found - menu.placements.begin() ), 3 );
    REQUIRE_FALSE( menu.pending.empty() );
    bool success = false;
    SECTION( "partial stack and replay" ) {
        success = true;
    }
    SECTION( "tile replaced" ) {
        here.ter_set( diagonal, ter_str_id( "t_wall" ) );
    }
    SECTION( "guest moved while choosing" ) {
        guest.setpos( here, feet + tripoint_rel_ms::east );
    }
    SECTION( "stack changed while choosing" ) {
        guest.get_wielded_item()->realtime_item_id++;
    }
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, menu.pending ) ) );
    INFO( reply.feedback );
    CHECK( reply.feedback.empty() == success );
    if( success ) {
        REQUIRE( here.i_at( diagonal ).size() == 1 );
        CHECK( here.i_at( diagonal ).begin()->charges == 3 );
        server.next_request = {};
        inventory_snapshot replay;
        REQUIRE( replay.read( server.handle( guest, here, menu.pending ) ) );
        CHECK_FALSE( replay.feedback.empty() );
    } else {
        CHECK( here.i_at( diagonal ).empty() );
    }
    REQUIRE( guest.get_wielded_item() );
    CHECK( guest.get_wielded_item()->charges == ( success ? 7 : 10 ) );
    CHECK( here.i_at( feet ).empty() );
}

TEST_CASE( "nearby_storage_transfer_targets_the_selected_empty_container",
           "[fp3d][nearby_container_transfer]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto source = feet + tripoint_rel_ms::west;
    const auto destination = feet + tripoint_rel_ms::north;
    here.furn_set( source, furn_str_id( "f_locker" ) );
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    item rounds( itype_id( "9mm" ), calendar::turn, 10 );
    rounds.realtime_item_id = 98124;
    auto stack = here.add_item_or_charges_ret_loc( source, rounds );
    REQUIRE( stack );
    REQUIRE( here.i_at( destination ).empty() );

    SECTION( "local inventory moves directly between the two containers in both world modes" ) {
        const bool realtime = GENERATE( false, true );
        CAPTURE( realtime );
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
        tracker.set_continuous_projection( realtime );
        auto &you = get_avatar();
        you.setpos( here, feet );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        fp3d_inventory::operation move;
        move.kind = fp3d_inventory::operation_kind::place;
        move.destination_tile = here.get_abs( destination );
        move.strict_destination = true;
        move.items.emplace_back( stack, 3 );
        REQUIRE( fp3d_inventory::execute( move, you, here ) );
        process_activity( you );
        REQUIRE( stack );
        CHECK( stack->charges == 7 );
        REQUIRE( here.i_at( destination ).size() == 1 );
        CHECK( here.i_at( destination ).begin()->charges == 3 );
        CHECK( here.i_at( feet ).empty() );
    }

    SECTION( "guest receives an empty target and can move source items without picking them up" ) {
        auto &tracker = get_creature_tracker();
        const bool previous = tracker.continuous_projection();
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
        tracker.set_continuous_projection( true );
        avatar guest;
        guest.set_body();
        guest.normalize();
        guest.setpos( here, feet );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        fp3d_inventory::hotbar bar;
        const fp3d_inventory::scoped_hotbar use( bar );
        inventory_session server;
        inventory_snapshot menu;
        REQUIRE( menu.read( server.handle( guest, here, "open" ) ) );
        REQUIRE( menu.details.size() == 1 );
        REQUIRE( menu.view.entries[0].nearby );
        const auto target = std::find_if( menu.view.groups.begin(), menu.view.groups.end(),
        [&]( const auto &group ) {
            return group.tile == here.get_abs( destination ) && !group.vehicle;
        } );
        REQUIRE( target != menu.view.groups.end() );
        REQUIRE( target->entries.empty() );
        CHECK_FALSE( target->source_sprite.empty() );
        const auto place = [&]( const tripoint_abs_ms &tile ) {
            const auto offered = std::find_if( menu.placements.begin(), menu.placements.end(),
            [&]( const auto &entry ) {
                return entry.position == tile && !entry.cargo;
            } );
            REQUIRE( offered != menu.placements.end() );
            menu.request( 0, "place", static_cast<int>( offered - menu.placements.begin() ), 3 );
            REQUIRE_FALSE( menu.pending.empty() );
        };
        bool success = false;
        SECTION( "empty target accepts part of the stack" ) {
            place( *target->tile );
            success = true;
        }
        SECTION( "replacement fixture cannot receive a stale drop" ) {
            place( *target->tile );
            here.furn_set( destination, furn_str_id( "f_null" ) );
        }
        SECTION( "source cannot be used as its own destination" ) {
            place( here.get_abs( source ) );
        }
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, menu.pending ) ) );
        INFO( reply.feedback );
        CHECK( reply.feedback.empty() == success );
        REQUIRE( stack );
        CHECK( stack->charges == ( success ? 7 : 10 ) );
        if( success ) {
            REQUIRE( here.i_at( destination ).size() == 1 );
            CHECK( here.i_at( destination ).begin()->charges == 3 );
            CHECK( here.i_at( destination ).begin()->realtime_item_id != stack->realtime_item_id );
        } else {
            CHECK( here.i_at( destination ).empty() );
        }
        CHECK( here.i_at( feet ).empty() );
    }
}

TEST_CASE( "backpack_icon_drop_focus_waits_for_a_completed_native_transfer",
           "[fp3d][container_icon_drop]" )
{
    using namespace fp3d_inventory;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &you = get_avatar();
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto destination = feet + tripoint_rel_ms::north;
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    you.setpos( here, feet );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const bool live = GENERATE( false, true );
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( live );

    item backpack( itype_id( "backpack" ) );
    REQUIRE( backpack.put_in( item( itype_id( "9mm" ), calendar::turn, 4 ),
                              pocket_type::CONTAINER ).success() );
    REQUIRE( you.wear_item( backpack, false ) );
    const auto view = capture( you, here, std::nullopt, true );
    const auto ammo = std::find_if( view.entries.begin(), view.entries.end(), []( const auto &entry ) {
        return entry.location && entry.location->typeId() == itype_id( "9mm" );
    } );
    REQUIRE( ammo != view.entries.end() );
    auto stack = ammo->location;
    REQUIRE( stack.has_parent() );
    REQUIRE( stack.held_by( you ) );
    const pickup_source_key target{ here.get_abs( destination ), false };
    const auto group = pickup_source_group( view, target );
    REQUIRE( group );
    CHECK( view.groups[*group].entries.empty() );

    operation move;
    move.kind = operation_kind::place;
    move.destination_tile = target.first;
    move.strict_destination = true;
    move.items.emplace_back( stack, 1 );
    move.pickup_focus = std::make_shared<placement_receipt>(
                           placement_receipt{ target, pickup_site( here, destination, false ) } );
    REQUIRE( execute( move, you, here ) );
    CHECK_FALSE( move.pickup_focus->focus( here, view ) );

    bool success = false;
    SECTION( "moving from inside the worn backpack opens the exact destination" ) {
        success = true;
    }
    SECTION( "cancel before any transfer" ) {
        you.cancel_activity();
    }
    SECTION( "capacity rejection does not focus the container" ) {
        const int volume = units::to_milliliter( here.max_volume( destination ) );
        const auto filled = here.add_item_or_charges_ret_loc( destination,
                            item( itype_id( "test_solid_1ml" ), calendar::turn, volume ), false );
        REQUIRE( filled );
        REQUIRE( here.free_volume( destination ) == 0_ml );
    }
    SECTION( "replacing even the same fixture before transfer invalidates its identity" ) {
        here.furn_set( destination, furn_str_id( "f_null" ) );
        here.furn_set( destination, furn_str_id( "f_locker" ) );
    }
    process_activity( you );
    const auto after = capture( you, here, std::nullopt, true );
    const auto focus = move.pickup_focus->focus( here, after );
    CHECK( focus.has_value() == success );
    REQUIRE( stack );
    CHECK( stack->charges == ( success ? 3 : 4 ) );
    CHECK( here.i_at( feet ).empty() );
    if( success ) {
        REQUIRE( focus );
        CHECK( *focus == target );
        REQUIRE( here.i_at( destination ).size() == 1 );
        CHECK( here.i_at( destination ).begin()->charges == 1 );
    }
}

TEST_CASE( "guest_backpack_icon_drop_restores_only_the_matching_confirmed_source",
           "[fp3d][container_icon_drop]" )
{
    using namespace fp3d_inventory;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    const tripoint_bub_ms feet( 62, 60, 0 );
    const auto selected = feet + tripoint_rel_ms::west;
    const auto destination = feet + tripoint_rel_ms::north;
    here.furn_set( selected, furn_str_id( "f_locker" ) );
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 98141 ) );
    guest.setpos( here, feet );
    item backpack( itype_id( "backpack" ) );
    backpack.realtime_item_id = 98142;
    item rounds( itype_id( "9mm" ), calendar::turn, 4 );
    rounds.realtime_item_id = 98143;
    REQUIRE( backpack.put_in( rounds, pocket_type::CONTAINER ).success() );
    REQUIRE( guest.wear_item( backpack, false ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot before;
    REQUIRE( before.read( server.handle( guest, here, "open" ) ) );
    const pickup_source_key old{ here.get_abs( selected ), false };
    const pickup_source_key target{ here.get_abs( destination ), false };
    before.selected_source = old;
    before.near_search = "remember my filter";
    const auto target_group = pickup_source_group( before.view, target );
    REQUIRE( target_group );
    CHECK( before.view.groups[*target_group].entries.empty() );
    const auto row = std::find_if( before.details.begin(), before.details.end(), []( const auto &detail ) {
        return detail.id == 98143;
    } );
    REQUIRE( row != before.details.end() );
    const auto from = row - before.details.begin();
    CHECK_FALSE( before.view.entries[from].equipped );
    CHECK_FALSE( before.view.entries[from].nearby );
    const auto offer = std::find_if( before.placements.begin(), before.placements.end(),
    [&]( const auto &tile ) { return tile.position == target.first && !tile.cargo; } );
    REQUIRE( offer != before.placements.end() );
    before.request( from, "place", offer - before.placements.begin(), 1, {}, -1, 0, true );
    REQUIRE_FALSE( before.pending.empty() );
    REQUIRE( before.requested_source == target );

    bool moved = false;
    bool switched = false;
    SECTION( "positive response changes the right-hand source" ) {
        moved = true;
        switched = true;
    }
    SECTION( "full container leaves the old source and the backpack stack alone" ) {
        const auto filled = here.add_item_or_charges_ret_loc( destination, item( itype_id( "test_solid_1ml" ),
                            calendar::turn, units::to_milliliter( here.max_volume( destination ) ) ), false );
        REQUIRE( filled );
        REQUIRE( here.free_volume( destination ) == 0_ml );
    }
    SECTION( "manual selection after dropping cancels the pending auto-focus" ) {
        before.requested_source.reset();
        moved = true;
    }
    SECTION( "the removed fixture is never replaced by a ground-pile target" ) {
        here.furn_set( destination, furn_str_id( "f_null" ) );
    }
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, before.pending ) ) );
    CHECK( reply.completed_source.has_value() == moved );
    std::reverse( reply.view.groups.begin(), reply.view.groups.end() );
    CHECK( reply.inherit_pickup_view( before ) == switched );
    CHECK( reply.selected_source == ( switched ? target : old ) );
    CHECK( reply.near_search == "remember my filter" );
    CHECK( guest.charges_of( itype_id( "9mm" ) ) == ( moved ? 3 : 4 ) );
    CHECK( here.i_at( feet ).empty() );
    if( switched ) {
        const auto updated = pickup_source_group( reply.view, target );
        REQUIRE( updated );
        CHECK_FALSE( reply.view.groups[*updated].entries.empty() );
    }
}

TEST_CASE( "guest_item_container_drop_respects_quantity_and_explicit_pocket",
           "[fp3d][guest_item_drop]" )
{
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    tracker.set_continuous_projection( true );
    const tripoint_bub_ms feet( 62, 60, 0 );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, feet );

    const itype_id solid( "test_solid_1ml" );
    auto first = here.add_item_or_charges_ret_loc( feet + point::west,
                       item( solid, calendar::turn, 7 ) );
    auto second = here.add_item_or_charges_ret_loc( feet + point::east,
                        item( solid, calendar::turn, 5 ) );
    REQUIRE( first );
    REQUIRE( second );
    first->realtime_item_id = 98131;
    second->realtime_item_id = 98132;
    item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
    can.realtime_item_id = 98133;
    const bool held = GENERATE( false, true );
    item_location destination;
    if( held ) {
        guest.set_wielded_item( can );
        destination = guest.get_wielded_item();
    } else {
        destination = here.add_item_or_charges_ret_loc( feet + point::north, can );
    }
    REQUIRE( destination );
    const auto pockets = destination->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    inventory_session server;
    inventory_snapshot snapshot;
    REQUIRE( snapshot.read( server.handle( guest, here, "open" ) ) );

    const auto row_for = [&]( std::uint64_t id ) {
        const auto row = std::find_if( snapshot.details.begin(), snapshot.details.end(),
        [&]( const auto &entry ) { return entry.id == id; } );
        REQUIRE( row != snapshot.details.end() );
        return static_cast<size_t>( row - snapshot.details.begin() );
    };
    const auto src = row_for( first->realtime_item_id );
    const auto other = row_for( second->realtime_item_id );
    const auto target = static_cast<int>( row_for( destination->realtime_item_id ) );
    int count = 0;
    int first_left = 0;
    int second_left = 5;
    int prior_fill = 0;
    SECTION( "normal drag moves one charge" ) {
        snapshot.request( src, "insert", target, 1, { src }, -1, 1 );
        count = 1;
        first_left = 6;
    }
    SECTION( "Shift drag moves the entire stack" ) {
        snapshot.request( src, "insert", target, 1, { src }, -1, 7 );
        count = 7;
    }
    SECTION( "multi-select moves both stacks" ) {
        snapshot.request( src, "insert", target, 1, { src, other } );
        count = 12;
        second_left = 0;
    }
    SECTION( "a nearly full pocket accepts only what fits and never overflows to its sibling" ) {
        REQUIRE( pockets[1]->insert_item( item( solid, calendar::turn, 249 ) ).success() );
        snapshot.request( src, "insert", target, 1, { src }, -1, 7 );
        count = 1;
        first_left = 6;
        prior_fill = 249;
    }
    SECTION( "a stale source stack is not moved by its old row number" ) {
        snapshot.request( src, "insert", target, 1, { src }, -1, 7 );
        first->charges = 6;
        first_left = 6;
    }
    REQUIRE_FALSE( snapshot.pending.empty() );
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, snapshot.pending ) ) );
    INFO( reply.feedback );
    CHECK( reply.feedback.empty() == ( count && !prior_fill ) );
    CHECK( ( first ? first->charges : 0 ) == first_left );
    CHECK( ( second ? second->charges : 0 ) == second_left );
    CHECK( pockets[0]->empty() );
    CHECK( ( pockets[1]->empty() ? 0 : pockets[1]->front().charges ) == prior_fill + count );
    CHECK_FALSE( guest.activity );
}

TEST_CASE( "guest_liquid_drag_offer_binds_the_explicit_destination_pocket",
           "[fp3d][guest_item_drop]" )
{
    using namespace fp3d_multiplayer;
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    const on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    const tripoint_bub_ms feet( 62, 60, 0 );
    host.setpos( here, feet + point::west );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 81994 ) );
    guest.setpos( here, feet );
    const itype_id liquid( "test_liquid_1ml" );
    item jug( itype_id( "jug_plastic" ) );
    REQUIRE( jug.put_in( item( liquid, calendar::turn, 8 ), pocket_type::CONTAINER ).success() );
    guest.set_wielded_item( jug );
    auto source = pour_source( guest.get_wielded_item() );
    REQUIRE( source );
    source->realtime_item_id = 98141;

    item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
    can.realtime_item_id = 98142;
    auto destination = here.add_item_or_charges_ret_loc( feet + point::east, can );
    REQUIRE( destination );
    const auto pockets = destination->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    const player_id remote{ 2 };
    REQUIRE( sim.attach_guest( remote, guest, 0 ) );
    const on_out_of_scope leave( [&] { sim.detach_guest( remote ); } );
    inventory_session server;
    inventory_snapshot snapshot;
    REQUIRE( snapshot.read( server.handle( guest, here, "open" ) ) );
    const auto row_for = [&]( std::uint64_t id ) {
        const auto row = std::find_if( snapshot.details.begin(), snapshot.details.end(),
        [&]( const auto &entry ) { return entry.id == id; } );
        REQUIRE( row != snapshot.details.end() );
        return static_cast<size_t>( row - snapshot.details.begin() );
    };
    const auto src = row_for( source->realtime_item_id );
    const auto dst = static_cast<int>( row_for( destination->realtime_item_id ) );
    CHECK_FALSE( snapshot.pour_offer( src, dst, -1 ) );
    const auto a = snapshot.pour_offer( src, dst, 0 );
    const auto b = snapshot.pour_offer( src, dst, 1 );
    REQUIRE( a );
    REQUIRE( b );
    CHECK( a != b );
    CHECK( snapshot.details[src].fill_targets[*b].second.amount >= 3 );
    snapshot.request( src, "pour", static_cast<int>( *b ), 3 );
    REQUIRE_FALSE( snapshot.pending.empty() );
    bool valid = true;
    SECTION( "specified quantity reaches only the explicit pocket" ) {
    }
    SECTION( "a seal change after selection rejects the old offer" ) {
        REQUIRE( pockets[1]->insert_item( item( liquid, calendar::turn, 1 ) ).success() );
        REQUIRE( pockets[1]->seal() );
        valid = false;
    }
    server.next_request = {};
    inventory_snapshot reply;
    REQUIRE( reply.read( server.handle( guest, here, snapshot.pending ) ) );
    if( valid ) {
        REQUIRE( is_container_pour( guest.activity ) );
        for( int i = 0; i < 41 && guest.activity; ++i ) {
            sim.step( 50ms, {} );
        }
        CHECK_FALSE( guest.activity );
        REQUIRE_FALSE( pockets[1]->empty() );
        CHECK( pockets[1]->front().charges == 3 );
    } else {
        CHECK_FALSE( guest.activity );
        CHECK_FALSE( reply.feedback.empty() );
        CHECK( pockets[1]->front().charges == 1 );
    }
    CHECK( pockets[0]->empty() );
    REQUIRE( source );
    CHECK( source->charges == ( valid ? 5 : 8 ) );
}

TEST_CASE( "live_liquid_menu_keeps_ground_separate_from_storage",
           "[fp3d][inventory][realtime_native]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto keg = origin + tripoint_rel_ms::east;
    const auto west = origin + tripoint_rel_ms::west;
    you.setpos( here, origin );
    here.furn_set( keg, furn_str_id( "f_wood_keg" ) );
    here.furn_set( west, furn_str_id( "f_crate_c" ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    item full( itype_id( "jug_plastic" ) );
    REQUIRE( full.put_in( item( itype_id( "water_clean" ), calendar::turn, 8 ),
                          pocket_type::CONTAINER ).success() );
    const bool nearby = GENERATE( true, false );
    item_location jug;
    if( nearby ) {
        jug = here.add_item_or_charges_ret_loc( origin, full );
    } else {
        you.set_wielded_item( full );
        jug = you.get_wielded_item();
    }
    REQUIRE( jug );
    const auto source = pour_source( jug );
    REQUIRE( source );
    const auto view = fp3d_inventory::capture( you, here, here.get_abs( origin ), true );
    std::vector<std::pair<std::string, liquid_pour>> containers;
    std::vector<std::pair<std::string, liquid_pour>> ground;
    fp3d_inventory::append_map_pours( you, here, {}, jug, containers, ground );
    CHECK( containers.empty() );
    CHECK( ground.empty() );
    fp3d_inventory::append_map_pours( you, here, view, jug, containers, ground );
    REQUIRE( containers.size() == 1 );
    CHECK( containers.front().second.map_target == here.get_abs( keg ) );
    CHECK( containers.front().second.source == source );
    bool feet = false;
    for( const auto &row : ground ) {
        REQUIRE( row.second.map_target );
        CHECK( *row.second.map_target != here.get_abs( west ) );
        CHECK( *row.second.map_target != here.get_abs( keg ) );
        CHECK( row.second.source == source );
        feet |= *row.second.map_target == here.get_abs( origin );
    }
    CHECK( feet );
    here.furn_set( keg, furn_str_id( "f_null" ) );
    if( GENERATE( true, false ) ) {
        here.furn_set( keg, furn_str_id( "f_wood_keg" ) );
    }
    CHECK_FALSE( start_liquid_pour( you, containers.front().second ) );
    CHECK( source->charges == 8 );
}

TEST_CASE( "realtime_attire_uses_native_cost_and_preserves_rejected_sources",
           "[fp3d][inventory][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope restore_safe_mode( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const tripoint_bub_ms nearby = origin + tripoint_rel_ms::east;
    const tripoint_bub_ms distant = origin + tripoint_rel_ms( 3, 0, 0 );
    const itype_id backpack( "backpack" );
    you.setpos( here, origin );
    you.set_moves( 125 );
    here.build_map_cache( origin.z(), true );
    constexpr player_id player{ 1 };
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player, 1440 );
    local_transport transport;
    game_session session( authority, transport );
    const auto add = [&]( tripoint_bub_ms at, const itype_id &type ) {
        item &placed = here.add_item_or_charges( at, item( type ) );
        return item_location( map_cursor( at ), &placed );
    };
    item_location coat = add( nearby, backpack );
    item_location rock = add( nearby, itype_id( "rock" ) );
    item_location unreachable = add( distant, backpack );
    fp3d_inventory::operation wear;
    wear.kind = fp3d_inventory::operation_kind::wear;
    wear.items.emplace_back( unreachable, 1 );
    CHECK_FALSE( fp3d_inventory::change_realtime_attire( wear, you, here ).empty() );
    CHECK( unreachable );
    wear.items = { { rock, 1 } };
    CHECK_FALSE( fp3d_inventory::change_realtime_attire( wear, you, here ).empty() );
    REQUIRE( rock );
    CHECK( rock.pos_bub( here ) == nearby );
    CHECK( you.get_moves() == 125 );

    wear.items = { { coat, 1 } };
    authority.stage_local_interaction( 1, [&]( avatar & actor, map & world ) {
        CHECK( fp3d_inventory::change_realtime_attire( wear, actor, world ).empty() );
    }, true );
    player_command apply;
    apply.sequence = 1;
    apply.local_interaction = true;
    REQUIRE( session.submit( player, apply ) );
    session.step( 50ms );
    CHECK_FALSE( coat );
    CHECK( you.amount_worn( backpack ) == 1 );
    CHECK( you.get_moves() == 125 );
    CHECK_FALSE( authority.can_start_interaction() );
    const auto credit = authority.checkpoint().activity_move_credit;
    CHECK( credit < 0 );
    const auto before_work = authority.time().action_time;
    session.step( 50ms );
    const auto elapsed_work = work_clock::elapsed( before_work, authority.time().action_time );
    CHECK( authority.checkpoint().activity_move_credit ==
           std::min<std::int64_t>( 0, credit + you.get_speed() * elapsed_work.count() ) );

    for( int elapsed_steps = 0; elapsed_steps < 300 && !authority.can_start_interaction();
         ++elapsed_steps ) {
        session.step( 50ms );
    }
    REQUIRE( authority.can_start_interaction() );
    const auto possessions = you.top_items_loc();
    const auto worn = std::find_if( possessions.begin(), possessions.end(), [&]( const auto &loc ) {
        return loc && loc->typeId() == backpack && you.is_worn( *loc );
    } );
    REQUIRE( worn != possessions.end() );
    fp3d_inventory::operation takeoff;
    takeoff.kind = fp3d_inventory::operation_kind::takeoff;
    takeoff.items.emplace_back( *worn, 1 );
    CHECK( fp3d_inventory::change_realtime_attire( takeoff, you, here ).empty() );
    CHECK( you.amount_worn( backpack ) == 0 );
    CHECK( you.has_amount( backpack, 1 ) );
}

TEST_CASE( "realtime_unload_one_stack_keeps_the_original_selection_until_completion",
           "[fp3d][inventory][unload_stack][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    const auto site = start + point::east;
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    // Choose a portion with enough volume for a real mid-action checkpoint.
    constexpr int stock = 4000;
    constexpr int take = 2300;
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id solid( "test_solid_1ml" );
    const itype_id rock( "rock" );
    auto bag = here.add_item_or_charges_ret_loc( site, item( itype_id( "backpack" ) ) );
    REQUIRE( bag );
    auto pockets = bag->get_all_contained_pockets();
    REQUIRE_FALSE( pockets.empty() );
    item_pocket &pocket = *pockets.front();
    REQUIRE( pocket.insert_item( item( solid, calendar::turn, stock ) ).success() );
    REQUIRE( pocket.insert_item( item( rock ) ).success() );
    const auto menu = plan_container_unload( you, bag );
    REQUIRE( menu );
    REQUIRE( menu->counts.size() == 2 );
    const size_t row = menu->types[1] == solid.str() ? 0 : 1;
    REQUIRE( menu->counts[row] == stock );
    CHECK_FALSE( menu->for_stack( row, 0 ) );
    CHECK_FALSE( menu->for_stack( row, -1 ) );
    CHECK_FALSE( menu->for_stack( row, stock + 1 ) );
    CHECK_FALSE( menu->for_stack( 2, 1 ) );
    CHECK_FALSE( menu->for_stack( 1 - row, 2 ) );
    const auto request = menu->for_stack( row, take );
    REQUIRE( request );
    REQUIRE( request->targets.size() == 2 );
    CHECK_FALSE( request->for_pocket( 1 ) );
    auto original = request->targets[1];
    const auto other = menu->targets[2 - row];
    REQUIRE( original );
    REQUIRE( other );
    REQUIRE( other->typeId() == rock );
    SECTION( "taking a non-charge item ignores a change to a sibling" ) {
        const auto single = menu->for_stack( 1 - row, 1 );
        REQUIRE( single );
        --original->charges;
        REQUIRE( start_container_unload( you, *single ) );
        for( int tick = 0; tick < 100 && you.activity; ++tick ) {
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        CHECK_FALSE( other );
        CHECK( you.amount_of( rock ) == 1 );
        REQUIRE( original );
        CHECK( original->charges == stock - 1 );
    }
    SECTION( "an oversize request or changed count cannot start" ) {
        auto stale = *request;
        stale.requested = stock + 1;
        CHECK_FALSE( start_container_unload( you, stale ) );
        --original->charges;
        CHECK_FALSE( start_container_unload( you, *request ) );
        CHECK_FALSE( you.activity );
    }
    const auto begin_split = [&] {
        REQUIRE( start_container_unload( you, *request ) );
        CHECK( you.activity.moves_total == you.item_handling_cost( item( solid, calendar::turn, take ) ) );
        const auto duration = authority.estimated_activity_time();
        REQUIRE( duration );
        CAPTURE( duration->count(), you.activity.moves_total );
        REQUIRE( *duration > 50ms );
        authority.step( 50ms, {} );
        REQUIRE( you.activity );
        REQUIRE( original );
        CHECK( original->count() == stock );
        CHECK( you.charges_of( solid ) == 0 );
        REQUIRE( original->realtime_item_id != 0 );
        return *duration;
    };
    const auto check_stopped = [&] {
        CHECK_FALSE( you.activity );
        REQUIRE( original );
        CHECK( original->count() == stock );
        CHECK( you.charges_of( solid ) == 0 );
        REQUIRE( other );
    };
    SECTION( "cancel does not split the stack" ) {
        begin_split();
        you.cancel_activity();
        authority.step( 50ms, {} );
        check_stopped();
    }
    SECTION( "the selected pocket becomes protected" ) {
        begin_split();
        pocket.settings.set_unloadable( false );
        authority.step( 50ms, {} );
        check_stopped();
    }
    SECTION( "the selected stack is replaced with an identical item" ) {
        begin_split();
        original.remove_item();
        REQUIRE( pocket.insert_item( item( solid, calendar::turn, stock ) ).success() );
        authority.step( 50ms, {} );
        CHECK_FALSE( you.activity );
        CHECK( you.charges_of( solid ) == 0 );
        CHECK( pocket.size() == 2 );
    }
    SECTION( "a saved partial selection splits once, retaining the source identity" ) {
        const auto duration = begin_split();
        const auto identity = original->realtime_item_id;
        std::ostringstream saved;
        {
            JsonOut out( saved );
            you.activity.serialize( out );
        }
        player_activity restored;
        restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
        REQUIRE( valid_container_unload( you, restored ) );
        CHECK( restored.position == take );
        restored.position = stock + 1;
        CHECK_FALSE( valid_container_unload( you, restored ) );
        restored.position = take;
        you.activity = std::move( restored );
        for( auto elapsed = 50ms; elapsed < duration; elapsed += 50ms ) {
            REQUIRE( you.activity );
            authority.step( 50ms, {} );
        }
        CHECK_FALSE( you.activity );
        REQUIRE( original );
        CHECK( original->count() == stock - take );
        CHECK( original->realtime_item_id == identity );
        CHECK( you.charges_of( solid ) == take );
        REQUIRE( other );
        CHECK( you.amount_of( rock ) == 0 );
        authority.step( 50ms, {} );
        CHECK( original->count() == stock - take );
        CHECK( you.charges_of( solid ) == take );
    }
}

TEST_CASE( "realtime_unload_small_portion_uses_one_tick_without_opening_other_pockets",
           "[fp3d][inventory][unload_stack][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms start( 65, 65, 0 );
    you.setpos( here, start );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id solid( "test_solid_1ml" );
    auto bag = here.add_item_or_charges_ret_loc( start + point::east,
               item( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
    REQUIRE( bag );
    const auto pockets = bag->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    REQUIRE( pockets[0]->insert_item( item( itype_id( "water_clean" ), calendar::turn, 1 ) ).success() );
    REQUIRE( pockets[0]->seal() );
    REQUIRE( pockets[1]->insert_item( item( solid, calendar::turn, 9 ) ).success() );
    const auto menu = plan_container_unload( you, bag );
    REQUIRE( menu );
    REQUIRE( menu->counts.size() == 1 );
    const auto choice = menu->for_stack( 0, 4 );
    REQUIRE( choice );
    REQUIRE( choice->pocket == 2 );
    REQUIRE( start_container_unload( you, *choice ) );
    const bool seal = GENERATE( false, true );
    if( seal ) {
        REQUIRE( pockets[1]->seal() );
    }
    authority.step( 50ms, {} );
    CHECK_FALSE( you.activity );
    REQUIRE( bag );
    REQUIRE( pockets[0]->sealed() );
    CHECK( pockets[0]->front().count() == 1 );
    REQUIRE_FALSE( pockets[1]->empty() );
    CHECK( pockets[1]->sealed() == seal );
    CHECK( pockets[1]->front().count() == ( seal ? 9 : 5 ) );
    CHECK( you.charges_of( solid ) == ( seal ? 0 : 4 ) );
}

TEST_CASE( "realtime_unload_from_carried_bottle_keeps_two_distinct_stacks",
           "[fp3d][inventory][unload_stack][realtime_native]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    here.build_map_cache( 0, true );
    const itype_id solid( "test_solid_1ml" );
    item_location bottle = you.i_add( item( itype_id( "bottle_plastic" ) ) );
    REQUIRE( bottle );
    REQUIRE( bottle.has_parent() );
    REQUIRE( bottle->put_in( item( solid, calendar::turn, 12 ), pocket_type::CONTAINER ).success() );
    const auto menu = plan_container_unload( you, bottle );
    REQUIRE( menu );
    const int amount = GENERATE( 3, 12 );
    const auto choice = menu->for_stack( 0, amount );
    REQUIRE( choice );
    REQUIRE( start_container_unload( you, *choice ) );
    authority.step( 50ms, {} );
    REQUIRE_FALSE( you.activity );
    REQUIRE( bottle );
    int inside = 0;
    int outside = 0;
    for( const item_location &loc : you.all_items_loc() ) {
        if( loc && loc->typeId() == solid ) {
            if( loc.has_parent() && loc.parent_item() == bottle ) {
                inside += loc->count();
            } else {
                outside += loc->count();
            }
        }
    }
    CHECK( inside == 12 - amount );
    CHECK( outside == amount );
    CHECK( here.i_at( you.pos_bub( here ) ).empty() );
}

TEST_CASE( "realtime_unload_requires_a_destination_before_consuming_the_source",
           "[fp3d][inventory][unload_stow]" )
{
    using namespace realtime;
    using namespace std::chrono_literals;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    on_out_of_scope safe( [] { g->set_safe_mode( SAFE_MODE_ON ); } );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms at( 65, 65, 0 );
    you.setpos( here, at );
    const itype_id solid( "test_solid_1ml" );
    const int amount = GENERATE( 3, 12 );
    CAPTURE( amount );
    item bag( itype_id( "backpack" ) );
    REQUIRE( bag.put_in( item( solid, calendar::turn, 12 ), pocket_type::CONTAINER ).success() );
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    native_player_simulation authority( *g, here, you, get_creature_tracker(), get_weather(),
                                        get_timed_events(), get_scent(), player_id{ 1 }, 50 );
    const auto begin = [&]( const item_location &source ) {
        here.build_map_cache( 0, true );
        const auto menu = plan_container_unload( you, source );
        REQUIRE( menu );
        const auto choice = amount == 12 ? menu : menu->for_stack( 0, amount );
        REQUIRE( choice );
        REQUIRE( start_container_unload( you, *choice ) );
        return choice->targets[1];
    };
    const auto finish = [&]( const item_location &original, int removed ) {
        for( int tick = 0; tick < 5 && you.activity; ++tick ) {
            authority.step( 50ms, {} );
        }
        REQUIRE_FALSE( you.activity );
        if( removed == 12 ) {
            CHECK_FALSE( original );
        } else {
            REQUIRE( original );
            CHECK( original->count() == 12 - removed );
        }
    };
    SECTION( "nearby contents reach the floor only when the tile accepts them" ) {
        const bool reject = GENERATE( false, true );
        CAPTURE( reject );
        auto source = here.add_item_or_charges_ret_loc( at + point::east, bag );
        REQUIRE( source );
        auto original = begin( source );
        if( reject ) {
            original->set_flag( flag_NO_DROP );
        }
        finish( original, reject ? 0 : amount );
        REQUIRE( here.i_at( at ).size() == ( reject ? 0u : 1u ) );
        if( !reject ) {
            CHECK( here.i_at( at ).begin()->count() == amount );
        }
        CHECK( you.charges_of( solid ) == 0 );
    }
    SECTION( "a moving passenger uses onboard storage or retains the stack" ) {
        const bool has_storage = GENERATE( false, true );
        CAPTURE( has_storage );
        auto *car = here.add_vehicle( vproto_id( "none" ), at, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, point_rel_ms::zero,
                                           vpart_id( has_storage ? "trunk" : "aisle" ) );
        REQUIRE( part >= 0 );
        here.rebuild_vehicle_level_caches();
        here.board_vehicle( at, &you );
        REQUIRE( you.in_vehicle );
        you.set_wielded_item( bag );
        car->velocity = 100;
        auto original = begin( you.get_wielded_item() );
        finish( original, has_storage ? amount : 0 );
        REQUIRE( here.i_at( at ).empty() );
        REQUIRE( here.i_at( you.pos_bub( here ) ).empty() );
        auto cargo = car->get_items( car->part( part ) );
        REQUIRE( cargo.size() == ( has_storage ? 1u : 0u ) );
        if( has_storage ) {
            CHECK( cargo.begin()->count() == amount );
        }
    }
    SECTION( "a newly tracked cargo source is rechecked before transfer" ) {
        const bool lock = GENERATE( false, true );
        CAPTURE( lock );
        auto *car = here.add_vehicle( vproto_id( "none" ), at + point::east, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, point_rel_ms::zero, vpart_id( "trunk" ) );
        REQUIRE( part >= 0 );
        here.rebuild_vehicle_level_caches();
        // The vehicle entered the bubble after the session started. Give the
        // authority its usual registration tick before opening the menu.
        authority.step( 50ms, {} );
        REQUIRE( car->realtime_entity_id != 0 );
        const auto stored = car->add_item( here, car->part( part ), bag );
        REQUIRE( stored );
        item_location source( vehicle_cursor( *car, part ), &**stored );
        auto original = begin( source );
        REQUIRE( car->part( part ).realtime_part_id != 0 );
        const auto before = car->total_mass( here );
        car->is_locked = lock;
        CHECK( plan_container_unload( you, source ).has_value() == !lock );
        finish( original, lock ? 0 : amount );
        CHECK( here.i_at( at ).empty() == lock );
        CHECK( car->total_mass( here ) == before - item( solid, calendar::turn, lock ? 0 : amount ).weight() );
    }
}

TEST_CASE( "realtime_inventory_seals_keep_pocket_numbers_and_cargo_contents",
           "[fp3d][inventory][realtime_single_work]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &you = get_avatar();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto tile = origin + tripoint_rel_ms::east;
    item can( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) );
    const auto pockets = can.get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    const item sample( itype_id( "test_solid_1ml" ) );
    REQUIRE( pockets[0]->insert_item( sample ).success() );
    REQUIRE( pockets[0]->seal() );
    REQUIRE( pockets[1]->insert_item( sample ).success() );
    REQUIRE( realtime::would_spill_on_stow( can ) );
    SECTION( "hidden pocket one does not rename pocket two" ) {
        auto nearby = here.add_item_or_charges_ret_loc( tile, can );
        REQUIRE( nearby );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto view = fp3d_inventory::capture( you, here, here.get_abs( tile ), true );
        int visible = 0;
        for( const auto &group : view.groups ) {
            if( group.container == nearby ) {
                ++visible;
                CHECK( group.pocket_index == 1 );
                CHECK( group.name.find( fp3d_ui::text( " / Pocket 2", " / 口袋 2" ) ) != std::string::npos );
                CHECK( group.entries.size() == 1 );
            }
        }
        CHECK( visible == 1 );
    }
    SECTION( "only a filled open pocket spills into the vehicle tile" ) {
        const bool emptied = GENERATE( true, false );
        if( emptied ) {
            pockets[1]->clear_items();
            CHECK_FALSE( realtime::would_spill_on_stow( can ) );
            tracker.set_continuous_projection( false );
            CHECK( realtime::would_spill_on_stow( can ) == can.is_bucket_nonempty() );
            tracker.set_continuous_projection( true );
        }
        auto *car = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
        REQUIRE( car );
        REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        const int trunk = car->install_part( here, point_rel_ms::zero, vpart_id( "trunk" ) );
        REQUIRE( trunk >= 0 );
        here.rebuild_vehicle_level_caches();
        REQUIRE( here.i_at( tile ).empty() );
        const auto stored = car->add_item( here, car->part( trunk ), can );
        REQUIRE( stored );
        const auto inside = ( **stored ).get_all_contained_pockets();
        REQUIRE( inside.size() == 2 );
        CHECK( inside[0]->sealed() );
        CHECK( inside[0]->size() == 1 );
        CHECK( inside[1]->empty() );
        CHECK( here.i_at( tile ).size() == ( emptied ? 0u : 1u ) );
    }
}

TEST_CASE( "fp3d_inventory_model_does_not_reveal_sealed_or_distant_items", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto nearby = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( nearby, item( itype_id( "rock" ) ) );
    here.furn_set( nearby, furn_str_id( "f_crate_c" ) );
    here.add_item_or_charges( you.pos_bub( here ) + tripoint_rel_ms( 0, 3, 0 ),
                              item( itype_id( "hammer" ) ) );
    here.build_map_cache( you.posz() );
    here.update_visibility_cache( you.posz() );
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const auto model = fp3d_inventory::capture( you, here );
    CHECK_FALSE( std::any_of( model.entries.begin(), model.entries.end(), []( const auto & row ) {
        return row.nearby;
    } ) );
    CHECK( std::any_of( model.groups.begin(), model.groups.end(), []( const auto & group ) {
        return group.capacity_l > 0;
    } ) );
    CHECK( calendar::turn == before_time );
    CHECK( rng_get_engine() == before_rng );
    here.furn_set( nearby, furn_str_id( "f_null" ) );
    const auto opened = fp3d_inventory::capture( you, here );
    const auto object = std::find_if( opened.entries.begin(),
    opened.entries.end(), []( const auto & row ) {
        return row.nearby;
    } );
    REQUIRE( object != opened.entries.end() );
    CHECK( object->location->typeId() == itype_id( "rock" ) );
    fp3d_inventory::operation pickup;
    pickup.items.emplace_back( object->location, 1 );
    REQUIRE( fp3d_inventory::execute( pickup, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_PICKUP" ) ) );
    process_activity( you );
    CHECK( here.i_at( nearby ).empty() );
    CHECK( you.has_amount( itype_id( "rock" ), 1 ) );
    CHECK_FALSE( fp3d_inventory::execute( pickup, you, here ) ); // Stale source must not duplicate.
}

TEST_CASE( "fp3d_hotbar_wields_through_native_cost_and_preserves_slot_handle", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    fp3d_inventory::clear_slots();
    fp3d_inventory::assign_slot( 0, knife );
    const auto action = fp3d_inventory::select_slot( 0, you );
    REQUIRE( action );
    const int before_moves = you.get_moves();
    REQUIRE( fp3d_inventory::execute( *action, you, here ) );
    REQUIRE( you.get_wielded_item() );
    CHECK( you.get_wielded_item()->typeId() == itype_id( "knife_combat" ) );
    CHECK( you.get_moves() < before_moves );
    const auto selected_again = fp3d_inventory::select_slot( 0, you );
    REQUIRE( selected_again );
    CHECK( selected_again->items.front().first == you.get_wielded_item() );
    fp3d_inventory::clear_slots();
    CHECK_FALSE( fp3d_inventory::select_slot( 1, you ) );
}

TEST_CASE( "fp3d_held_item_hud_follows_native_wield_independently_of_hotbar", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    fp3d_inventory::clear_slots();
    CHECK( fp3d_hud::capture( you ).held_item_icon.id.empty() );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    fp3d_inventory::assign_slot( 0, knife );
    const auto first = fp3d_inventory::select_slot( 0, you );
    REQUIRE( first );
    REQUIRE( fp3d_inventory::execute( *first, you, here ) );
    const auto armed = fp3d_hud::capture( you );
    CHECK( armed.held_item_icon.id == "knife_combat" );
    REQUIRE( armed.hotbar_icons.size() == 8 );
    CHECK( armed.hotbar_icons[0].id == "knife_combat" );
    REQUIRE( you.i_add( you.remove_weapon() ) );
    CHECK( fp3d_hud::capture( you ).held_item_icon.id.empty() );
    const auto hammer = you.i_add( item( itype_id( "hammer" ) ) );
    fp3d_inventory::assign_slot( 1, hammer );
    const auto second = fp3d_inventory::select_slot( 1, you );
    REQUIRE( second );
    REQUIRE( fp3d_inventory::execute( *second, you, here ) );
    fp3d_inventory::clear_slots();
    const auto independent = fp3d_hud::capture( you );
    CHECK( independent.held_item_icon.id == "hammer" );
    CHECK( independent.hotbar_icons.size() == 8 );
    CHECK( independent.hotbar_icons[1].id.empty() );
}

TEST_CASE( "fp3d_hotbar_keeps_previous_item_slot_after_storing_wielded_item", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    const auto hammer = you.i_add( item( itype_id( "hammer" ) ) );
    fp3d_inventory::clear_slots();
    fp3d_inventory::assign_slot( 0, knife );
    fp3d_inventory::assign_slot( 1, hammer );

    const auto first = fp3d_inventory::select_slot( 0, you );
    REQUIRE( first );
    REQUIRE( fp3d_inventory::execute( *first, you, here ) );
    REQUIRE( you.get_wielded_item()->typeId() == itype_id( "knife_combat" ) );

    const item stored_knife = you.remove_weapon();
    REQUIRE( you.i_add( stored_knife ) );
    const auto second = fp3d_inventory::select_slot( 1, you );
    REQUIRE( second );
    REQUIRE( fp3d_inventory::execute( *second, you, here ) );
    REQUIRE( you.get_wielded_item()->typeId() == itype_id( "hammer" ) );

    const auto icons = fp3d_inventory::slot_icons( you );
    REQUIRE( icons.size() == 8 );
    CHECK( icons[0].id == "knife_combat" );
    CHECK( icons[1].id == "hammer" );
    const auto previous = fp3d_inventory::select_slot( 0, you );
    REQUIRE( previous );
    CHECK( previous->items.front().first->typeId() == itype_id( "knife_combat" ) );
    fp3d_inventory::clear_slots();
}

TEST_CASE( "fp3d_hotbar_survives_avatar_save_reload", "[fp3d][inventory][hotbar_save]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    fp3d_inventory::clear_slots();
    auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    const auto hammer = you.i_add( item( itype_id( "hammer" ) ) );
    REQUIRE( knife );
    REQUIRE( hammer );
    knife->invlet = 'a';
    fp3d_inventory::assign_slot( 0, knife );
    fp3d_inventory::assign_slot( 1, hammer );
    // Another item of the same type must not steal the saved assignment.
    auto spare = you.i_add( item( itype_id( "knife_combat" ) ) );
    REQUIRE( spare );
    spare->invlet = 'b';
    REQUIRE( fp3d_inventory::select_slot( 1, you ) );

    SECTION( "wielded_item_and_nested_inventory_restore" ) {
        const auto action = fp3d_inventory::select_slot( 1, you );
        REQUIRE( action );
        REQUIRE( fp3d_inventory::execute( *action, you, get_map() ) );
    }
    SECTION( "stored_item_restores_after_switching" ) {
        const auto first = fp3d_inventory::select_slot( 0, you );
        REQUIRE( first );
        REQUIRE( fp3d_inventory::execute( *first, you, get_map() ) );
        const item stored = you.remove_weapon();
        REQUIRE( you.i_add( stored ) );
        const auto second = fp3d_inventory::select_slot( 1, you );
        REQUIRE( second );
        REQUIRE( fp3d_inventory::execute( *second, you, get_map() ) );
    }
    SECTION( "dropped_item_does_not_restore" ) {
        fp3d_inventory::operation drop;
        drop.kind = fp3d_inventory::operation_kind::drop;
        drop.items.emplace_back( knife, 1 );
        REQUIRE( fp3d_inventory::execute( drop, you, get_map() ) );
        process_activity( you );
        CHECK_FALSE( fp3d_inventory::select_slot( 0, you ) );
        REQUIRE( fp3d_inventory::select_slot( 1, you ) );
    }
    const bool first_assigned = fp3d_inventory::slot_icons( you )[0].id == "knife_combat";
    std::string saved_identity;
    if( first_assigned ) {
        const auto assigned = fp3d_inventory::select_slot( 0, you );
        REQUIRE( assigned );
        saved_identity = std::string( 1, assigned->items.front().first->invlet );
        REQUIRE( fp3d_inventory::select_slot( 1, you ) );
    }
    std::ostringstream saved;
    JsonOut json( saved );
    you.serialize( json );
    CHECK( saved.str().find( "\"fp3d_hotbar\"" ) != std::string::npos );
    fp3d_inventory::clear_slots();
    CHECK( fp3d_inventory::slot_icons( you )[0].id.empty() );
    const JsonObject saved_data = json_loader::from_string( saved.str() ).get_object();
    // Reuse the native avatar save while intentionally loading only its hotbar.
    saved_data.allow_omitted_members();
    fp3d_inventory::load_slots( you, saved_data );
    CHECK( fp3d_inventory::active_slot() == 1 );
    const auto icons = fp3d_inventory::slot_icons( you );
    REQUIRE( icons.size() == 8 );
    CHECK( icons[0].id == ( first_assigned ? "knife_combat" : "" ) );
    CHECK( icons[1].id == "hammer" );
    for( size_t i = 2; i < icons.size(); ++i ) {
        CHECK( icons[i].id.empty() );
    }
    if( first_assigned ) {
        const auto restored = fp3d_inventory::select_slot( 0, you );
        REQUIRE( restored );
        CHECK( std::string( 1, restored->items.front().first->invlet ) == saved_identity );
    }
    // Characters saved before hotbars existed start empty, never using another character's slots.
    fp3d_inventory::load_slots( you, json_loader::from_string( "{}" ).get_object() );
    CHECK( fp3d_inventory::active_slot() == 0 );
    for( const auto &icon : fp3d_inventory::slot_icons( you ) ) {
        CHECK( icon.id.empty() );
    }
    fp3d_inventory::clear_slots();
}

TEST_CASE( "filtered_sinew_pickup_preserves_the_rest_of_the_pile", "[pickup_pile]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    const int mode = GENERATE( 0, 1, 2 );
    CAPTURE( mode );
    avatar &who = mode == 2 ? guest : host;
    REQUIRE( who.wear_item( item( itype_id( "backpack" ) ), false ) );
    const auto tile = who.pos_bub( here );
    here.ter_set( tile, ter_id( "t_floor" ) );
    const itype_id sinew( "sinew" );
    const int stacks = 128;
    for( int k = 0; k < stacks; ++k ) {
        auto &fiber = here.add_item( tile, item( sinew ) );
        fiber.charges = 3;
        fiber.realtime_item_id = 7510000 + k;
        here.add_item( tile, item( itype_id( "meat" ) ) ).realtime_item_id = 7520000 + k;
    }
    who.i_add( item( itype_id( "sewing_kit" ) ) )->realtime_item_id = 7530000;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode != 0 ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode != 0 ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    inventory_session server;
    inventory_snapshot panel;
    if( mode == 2 ) {
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
    } else {
        panel.view = fp3d_inventory::capture( who, here );
    }
    const auto opened = clock::now();
    std::set<size_t> selected;
    const auto name = item::nname( sinew );
    for( size_t i = 0; i < panel.view.entries.size(); ++i ) {
        const auto &e = panel.view.entries[i];
        if( e.nearby && lcmatch( e.name, name ) ) {
            selected.insert( i );
        }
    }
    REQUIRE( selected.size() == stacks );
    if( mode == 2 ) {
        panel.pickup_selection( panel.view, *selected.begin(), selected );
        REQUIRE_FALSE( panel.pending.empty() );
        server.next_request = {};
        inventory_snapshot reply;
        REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
        CHECK( reply.feedback.empty() );
    } else {
        fp3d_inventory::operation action;
        action.kind = fp3d_inventory::operation_kind::pickup;
        for( size_t i : selected ) {
            const auto &loc = panel.view.entries[i].location;
            action.items.emplace_back( loc, loc->count() );
        }
        REQUIRE( fp3d_inventory::execute( action, who, here ) );
        process_activity( who );
    }
    const auto done = clock::now();
    std::fprintf( stderr, "sinew timing %d: open %lld us, select+pickup %lld us\n", mode,
                  static_cast<long long>( std::chrono::duration_cast<std::chrono::microseconds>( opened - start ).count() ),
                  static_cast<long long>( std::chrono::duration_cast<std::chrono::microseconds>( done - opened ).count() ) );
    CHECK( here.i_at( tile ).size() == stacks );
    CHECK( who.charges_of( sinew ) == 3 * stacks );
    if( mode == 2 ) {
        CHECK( host.charges_of( sinew ) == 0 );
    }
}

TEST_CASE( "realtime_drag_picks_up_the_selected_stacks", "[fp3d][pickup_drag]" )
{
    using namespace realtime;
    using namespace fp3d_multiplayer;
    clear_avatar();
    clear_map();
    clear_npcs();
    set_time_to_day();
    auto &here = get_map();
    auto &host = get_avatar();
    host.setpos( here, tripoint_bub_ms( 63, 65, 0 ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 87352 ) );
    guest.setpos( here, tripoint_bub_ms( 64, 65, 0 ) );
    const int mode = GENERATE( 0, 1, 2 );
    CAPTURE( mode );
    avatar &who = mode == 2 ? guest : host;
    REQUIRE( who.wear_item( item( itype_id( "backpack" ) ), false ) );
    const auto tile = who.pos_bub( here );
    here.ter_set( tile, ter_id( "t_floor" ) );
    const itype_id rock( "rock" ), apple( "apple" ), book( "file" );
    item stack( rock );
    stack.charges = 5;
    REQUIRE( stack.count() == 5 );
    here.add_item_or_charges( tile, stack ).realtime_item_id = 7100001;
    here.add_item_or_charges( tile, item( apple ) ).realtime_item_id = 7100002;
    here.add_item_or_charges( tile, item( book ) ).realtime_item_id = 7100003;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    native_player_simulation sim( *g, here, host, get_creature_tracker(), get_weather(),
                                  get_timed_events(), get_scent(), player_id{ 1 }, 30 );
    if( mode != 0 ) {
        REQUIRE( sim.attach_guest( player_id{ 2 }, guest, 0 ) );
    }
    on_out_of_scope detach( [&] {
        if( mode != 0 ) {
            sim.detach_guest( player_id{ 2 } );
        }
    } );
    if( mode == 2 ) {
        inventory_session server;
        inventory_snapshot panel;
        REQUIRE( panel.read( server.handle( guest, here, "open" ) ) );
        auto view = std::move( panel.view );
        const auto row = [&]( const itype_id &id ) {
            const auto it = std::find_if( panel.details.begin(), panel.details.end(),
            [&]( const auto &d ) { return d.sprite == id.str(); } );
            REQUIRE( it != panel.details.end() );
            return static_cast<size_t>( it - panel.details.begin() );
        };
        const size_t first = row( rock ), second = row( apple ), other = row( book );
        const std::set<size_t> selected{ first, second, row( itype_id( "backpack" ) ) };
        SECTION( "dragging an unselected row does not pick up the selection" ) {
            panel.pickup_selection( view, other, selected );
            server.next_request = {};
            inventory_snapshot reply;
            REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
            CHECK( guest.has_amount( book, 1 ) );
            CHECK_FALSE( guest.has_amount( apple, 1 ) );
            CHECK( here.i_at( tile ).size() == 2 );
            return;
        }
        SECTION( "dragging the second selected row submits one batch" ) {
            panel.pickup_selection( view, second, selected );
            REQUIRE_FALSE( panel.pending.empty() );
            server.next_request = {};
            inventory_snapshot reply;
            REQUIRE( reply.read( server.handle( guest, here, panel.pending ) ) );
            INFO( reply.feedback );
            REQUIRE( reply.feedback.empty() );
            CHECK( std::count_if( reply.view.entries.begin(), reply.view.entries.end(),
            []( const auto &e ) { return e.nearby; } ) == 1 );
        }
    } else {
        fp3d_inventory::operation action;
        action.kind = fp3d_inventory::operation_kind::pickup;
        const auto view = fp3d_inventory::capture( who, here );
        for( const auto &entry : view.entries ) {
            if( entry.nearby && entry.location->typeId() != book ) {
                action.items.emplace_back( entry.location, entry.location->count() );
            }
        }
        REQUIRE( action.items.size() == 2 );
        REQUIRE( fp3d_inventory::execute( action, who, here ) );
        process_activity( who );
    }
    REQUIRE( here.i_at( tile ).size() == 1 );
    CHECK( here.i_at( tile ).begin()->typeId() == book );
    CHECK( who.has_amount( apple, 1 ) );
    CHECK( who.has_item_with( [&]( const item &it ) {
        return it.typeId() == rock && it.count() == 5;
    } ) );
    CHECK_FALSE( ( mode == 2 ? host : guest ).has_amount( apple, 1 ) );
}

TEST_CASE( "guest_drag_keeps_selected_container_contents_together", "[fp3d][pickup_drag]" )
{
    fp3d_multiplayer::inventory_snapshot panel;
    fp3d_inventory::model view;
    view.entries.resize( 5 );
    panel.details.resize( 5 );
    view.groups.resize( 2 );
    for( size_t i = 0; i < 5; ++i ) {
        panel.details[i].id = 100 + i;
        view.entries[i].nearby = true;
    }
    panel.details[0].pockets.push_back( 0 );
    view.groups[0].entries.push_back( 1 );
    panel.details[1].pockets.push_back( 1 );
    view.groups[1].entries.push_back( 2 );
    view.entries[3].corpse_busy = true;
    panel.pickup_selection( view, 2, { 0, 2, 3, 4 } );
    const auto request = json_loader::from_string( panel.pending ).get_object();
    request.allow_omitted_members();
    CHECK( request.get_string( "verb" ) == "pickup_many" );
    const auto ids = request.get_array( "pickup_ids" );
    REQUIRE( ids.size() == 2 );
    CHECK( ids[0].get_uint64() == 100 );
    CHECK( ids[1].get_uint64() == 104 );
}

TEST_CASE( "realtime_targeted_pickup_keeps_the_selected_storage", "[fp3d][inventory][realtime]" )
{
    clear_avatar();
    clear_map();
    map &here = get_map();
    const tripoint_bub_ms p( 65, 64, 0 );
    here.ter_set( p, ter_str_id( "t_floor" ) );
    SECTION( "Changing contents is fine, replacing the furniture is not" ) {
        here.furn_set( p, furn_str_id( "f_bookcase" ) );
        REQUIRE( fp3d_inventory::storage_furniture( here, p ) );
        const fp3d_inventory::pickup_site site( here, p );
        REQUIRE( site.matches( here ) );
        here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
        CHECK( site.matches( here ) );
        here.furn_set( p, furn_str_id( "f_locker" ) );
        CHECK_FALSE( site.matches( here ) );
        const fp3d_inventory::pickup_site locker( here, p );
        REQUIRE( locker.matches( here ) );
        here.furn_set( p, furn_str_id( "f_null" ) );
        CHECK_FALSE( locker.matches( here ) );
    }
    SECTION( "An identical backpack cannot inherit a pending interaction" ) {
        const itype_id bag( "backpack" );
        here.add_item_or_charges( p, item( bag ) );
        const fp3d_inventory::pickup_site original( here, p );
        REQUIRE( original.matches( here ) );
        here.i_clear( p );
        CHECK_FALSE( original.matches( here ) );
        here.add_item_or_charges( p, item( bag ) );
        CHECK_FALSE( original.matches( here ) );
        CHECK( fp3d_inventory::pickup_site( here, p ).matches( here ) );
    }
    SECTION( "E keeps the displayed container on a pile, even when another bag looks identical" ) {
        here.furn_set( p, furn_str_id( "f_null" ) );
        here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
        const itype_id bag( "backpack" );
        here.add_item_or_charges( p, item( bag ) );
        REQUIRE( here.maptile_at( p ).get_uppermost_item().typeId() == bag );
        const fp3d_inventory::pickup_site original( here, p );
        REQUIRE( original.matches( here ) );
        here.add_item_or_charges( p, item( bag ) );
        CHECK_FALSE( original.matches( here ) );
        const fp3d_inventory::pickup_site current( here, p );
        CHECK( current.matches( here ) );
        here.i_clear( p );
        CHECK_FALSE( current.matches( here ) );
    }
    SECTION( "Ground, cargo and replacement cargo are distinct sources" ) {
        const fp3d_inventory::pickup_site ground( here, p );
        vehicle *cart = here.add_vehicle( vproto_id( "shopping_cart" ), p, 0_degrees, 100, 0 );
        REQUIRE( cart );
        REQUIRE_FALSE( ground.matches( here ) );
        const fp3d_inventory::pickup_site site( here, p );
        REQUIRE( site.matches( here ) );
        const auto cargo = here.veh_at( p ).cargo();
        REQUIRE( cargo );
        REQUIRE( cargo->part().realtime_part_id != 0 );
        cart->part( cargo->part_index() ).realtime_part_id = ++cart->realtime_last_part;
        CHECK_FALSE( site.matches( here ) );
        const fp3d_inventory::pickup_site replacement( here, p );
        REQUIRE( replacement.matches( here ) );
        here.destroy_vehicle( cart );
        CHECK_FALSE( replacement.matches( here ) );
    }
}

TEST_CASE( "realtime_cabin_pickup_follows_the_selected_bay",
           "[fp3d][inventory][realtime_vehicle]" )
{
    using namespace realtime;
    clear_avatar();
    clear_map();
    clear_vehicles();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope cleanup( [&] {
        if( you.in_vehicle ) {
            here.unboard_passenger( you, you.pos_bub( here ) );
        }
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin + tripoint_rel_ms::north );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    car->realtime_entity_id = 101;
    std::vector<int> parts;
    for( int x = 0; x < 3; ++x ) {
        const point_rel_ms mount( x, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        const int part = car->install_part( here, mount, vpart_id( x == 0 ? "seat" : "trunk" ) );
        REQUIRE( part >= 0 );
        parts.push_back( part );
    }
    const int bay = parts[1];
    const auto tile = car->bub_part_pos( here, bay );
    const auto original = here.get_abs( tile );
    here.rebuild_vehicle_level_caches();
    here.board_vehicle( origin, &you );
    REQUIRE( passenger_seat( *car, you ) == parts[0] );
    REQUIRE( car->add_item( here, car->part( bay ), item( itype_id( "rock" ) ) ) );
    here.add_item_or_charges( tile, item( itype_id( "apple" ) ) );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    const auto target = bind_cabin_cargo( here, you, tile );
    REQUIRE( target );
    REQUIRE( target->resolve( here, you ) == original );
    CHECK_FALSE( bind_cabin_cargo( here, you, car->bub_part_pos( here, parts[2] ) ) );
    SECTION( "the 3D tap hint follows the targeted bay even with an item on the road" ) {
        fp3d_targeting::target hit{ you.pos_abs(), original, fp3d_targeting::kind::vehicle, "trunk" };
        hit.vehicle_part = bay;
        hit.vehicle_origin = car->pos_abs();
        hit.vehicle_mount_x = car->part( bay ).mount.x();
        hit.vehicle_mount_y = car->part( bay ).mount.y();
        REQUIRE( fp3d_interaction::can_browse_on_tap( you, here, hit ) );
        ++hit.vehicle_mount_x;
        CHECK_FALSE( fp3d_interaction::can_browse_on_tap( you, here, hit ) );
    }
    SECTION( "a cabin menu follows its cargo instead of picking up from the road" ) {
        const bool moving = GENERATE( true, false );
        car->realtime_pose = ground_vehicle_pose( *car );
        car->realtime_pose->speed = moving ? 0.25 : 0.0;
        std::vector<fp3d_quick_menu::entry> entries{
            { "Examine", "", ACTION_EXAMINE, nullptr },
            { "Ground", "", ACTION_PICKUP, nullptr }
        };
        fp3d_interaction::add_cabin_actions( entries, here, you, original, std::nullopt, target );
        REQUIRE( entries.size() == ( moving ? 1u : 2u ) );
        REQUIRE( entries.front().command );
        CHECK( std::string( entries.front().command ) == "REALTIME_CABIN_CARGO" );
        if( !moving ) {
            CHECK( entries.back().action == ACTION_EXAMINE );
        }
        car->part( bay ).realtime_part_id = ++car->realtime_last_part;
        fp3d_interaction::add_cabin_actions( entries, here, you, original, std::nullopt, target );
        CHECK( entries.empty() );
    }
    SECTION( "rendered rotation and fractional translation select the same bay" ) {
        auto pose = ground_vehicle_pose( *car );
        pose.heading = 90;
        pose.x += 0.4;
        pose.y -= 0.2;
        const auto local = car->part( bay ).mount - car->pivot_anchor[0];
        const world_position hit{ pose.x - local.y(), pose.y + local.x(), you.posz() };
        const auto picked = pick_cabin_cargo( here, you, pose, hit );
        REQUIRE( picked );
        CHECK( picked->part_id == target->part_id );
        CHECK_FALSE( pick_cabin_cargo( here, you, pose, { hit.x, hit.y, hit.z + 1 } ) );
    }
    SECTION( "a moving rider can access the bay but not the road beneath it" ) {
        auto ground = here.add_item_or_charges_ret_loc( tile, item( itype_id( "jug_plastic" ) ) );
        REQUIRE( ground );
        REQUIRE_FALSE( container_work_site( you, ground ).empty() );
        const auto view = fp3d_inventory::capture( you, here, original, true, true );
        item_location inside;
        for( const auto &entry : view.entries ) {
            if( entry.nearby ) {
                inside = entry.location;
                break;
            }
        }
        REQUIRE( inside );
        const auto bay_site = container_work_site( you, inside );
        REQUIRE_FALSE( bay_site.empty() );
        car->realtime_pose = ground_vehicle_pose( *car );
        car->realtime_pose->speed = 0.01;
        CHECK( container_work_site( you, ground ).empty() );
        CHECK( container_work_site( you, inside ) == bay_site );
    }
    SECTION( "a measured pour stays bound to the bottle in the original bay" ) {
        const itype_id jug( "jug_plastic" );
        item full( jug );
        REQUIRE( full.put_in( item( itype_id( "water_clean" ), calendar::turn, 8 ),
                              pocket_type::CONTAINER ).success() );
        you.set_wielded_item( full );
        auto source = pour_source( you.get_wielded_item() );
        REQUIRE( source );
        REQUIRE( car->add_item( here, car->part( bay ), item( jug ) ) );
        const auto view = fp3d_inventory::capture( you, here, original, true, true );
        item_location bottle;
        for( const auto &entry : view.entries ) {
            if( entry.nearby && entry.location && entry.location->typeId() == jug ) {
                bottle = entry.location;
            }
        }
        REQUIRE( bottle );
        auto pour = plan_liquid_pour( you, source, bottle );
        REQUIRE( pour );
        pour->requested = 3;
        REQUIRE( start_liquid_pour( you, *pour ) );
        activity_handlers::fill_liquid_do_turn( &you.activity, &you );
        REQUIRE( you.activity );
        REQUIRE( bottle );
        CHECK( bottle->total_contained_volume() == 500_ml );
        CHECK( source->charges == 6 );
        SECTION( "passenger and bottle move together" ) {
            car->precalc_mounts( 1, 0_degrees, car->pivot_anchor[0] );
            REQUIRE( here.displace_vehicle( *car, tripoint_rel_ms::south, true, {}, true ) );
            here.build_map_cache( 0, true );
            here.update_visibility_cache( 0 );
            REQUIRE( bottle.pos_abs() == original + tripoint_rel_ms::south );
            activity_handlers::fill_liquid_do_turn( &you.activity, &you );
            CHECK_FALSE( you.activity );
            CHECK( source->charges == 5 );
            CHECK( bottle->total_contained_volume() == 750_ml );
        }
        SECTION( "invalidated pour" ) {
            SECTION( "the bay is replaced" ) {
                car->part( bay ).realtime_part_id = ++car->realtime_last_part;
            }
            SECTION( "the chassis identity changes" ) {
                ++car->realtime_entity_id;
            }
            SECTION( "the passenger disembarks" ) {
                here.unboard_passenger( you, origin );
            }
            activity_handlers::fill_liquid_do_turn( &you.activity, &you );
            CHECK_FALSE( you.activity );
            CHECK( source->charges == 6 );
        }
    }
    SECTION( "cargo rows follow the vehicle without exposing the road" ) {
        const auto view = fp3d_inventory::capture( you, here, original, true, true );
        item_location selected;
        int nearby = 0;
        for( const auto &entry : view.entries ) {
            if( entry.nearby ) {
                ++nearby;
                selected = entry.location;
            }
        }
        REQUIRE( nearby == 1 );
        REQUIRE( selected );
        REQUIRE( selected->typeId() == itype_id( "rock" ) );
        for( const auto &group : view.groups ) {
            if( group.tile ) {
                CHECK( group.vehicle );
            }
        }
        you.wear_item( item( itype_id( "backpack" ) ), false );
        const auto carried = you.i_add( item( itype_id( "hammer" ) ) );
        REQUIRE( carried );
        fp3d_inventory::operation transfer;
        transfer.kind = fp3d_inventory::operation_kind::place;
        transfer.items.emplace_back( carried, 1 );
        transfer.destination_tile = original;
        transfer.to_vehicle = true;
        car->precalc_mounts( 1, 0_degrees, car->pivot_anchor[0] );
        REQUIRE( here.displace_vehicle( *car, tripoint_rel_ms::south, true, {}, true ) );
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        const auto moved = target->resolve( here, you );
        REQUIRE( moved );
        CHECK( *moved == original + tripoint_rel_ms::south );
        REQUIRE( selected );
        CHECK( selected.pos_abs() == *moved );
        CHECK( fp3d_inventory::accessible( selected, you, here ) );
        CHECK_FALSE( fp3d_inventory::follow_cabin_cargo( transfer, *target, *moved, you, here ) );
        transfer.to_vehicle = false;
        CHECK_FALSE( fp3d_inventory::follow_cabin_cargo( transfer, *target, original, you, here ) );
        transfer.to_vehicle = true;
        REQUIRE( fp3d_inventory::follow_cabin_cargo( transfer, *target, original, you, here ) );
        CHECK( transfer.destination_tile == moved );
        CHECK( transfer.strict_destination );
        REQUIRE( fp3d_inventory::execute( transfer, you, here ) );
        REQUIRE( you.has_activity( activity_id( "ACT_MOVE_ITEMS" ) ) );
        process_activity( you );
        const auto cargo = here.veh_at( here.get_bub( *moved ) ).cargo();
        REQUIRE( cargo );
        CHECK( cargo->items().size() == 2 );
        CHECK( here.i_at( here.get_bub( original ) ).size() == 1 );
        CHECK( here.i_at( here.get_bub( *moved ) ).empty() );
    }
    SECTION( "part replacement at the same mount invalidates the selection" ) {
        car->part( bay ).realtime_part_id = ++car->realtime_last_part;
        CHECK_FALSE( target->resolve( here, you ) );
        CHECK( bind_cabin_cargo( here, you, tile ) );
    }
    SECTION( "damage to the selected bay invalidates the selection" ) {
        car->set_hp( car->part( bay ), 0, true );
        CHECK_FALSE( target->resolve( here, you ) );
    }
    SECTION( "leaving the vehicle ends the interaction even at the same distance" ) {
        here.unboard_passenger( you, origin );
        CHECK_FALSE( target->resolve( here, you ) );
        CHECK_FALSE( bind_cabin_cargo( here, you, tile ) );
    }
}

TEST_CASE( "fp3d_nearby_vehicle_cargo_uses_native_item_locations", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    vehicle *cart = here.add_vehicle( vproto_id( "shopping_cart" ), p, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( p ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    REQUIRE( cart->add_item( here, cargo->part(), item( itype_id( "rock" ) ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    const auto model = fp3d_inventory::capture( you, here );
    const auto row = std::find_if( model.entries.begin(),
    model.entries.end(), []( const auto & entry ) {
        return entry.nearby && entry.location.where_recursive() == item_location::type::vehicle;
    } );
    REQUIRE( row != model.entries.end() );
    CHECK( row->location->typeId() == itype_id( "rock" ) );
    fp3d_inventory::operation action;
    action.items.emplace_back( row->location, 1 );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_PICKUP" ) ) );
    process_activity( you );
    CHECK( cargo->items().empty() );
    CHECK( you.has_amount( itype_id( "rock" ), 1 ) );
}

TEST_CASE( "fp3d_container_transfer_can_cancel_and_rejects_cycles", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto bag = you.top_items_loc().front();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto objects = here.i_at( p );
    item_location rock( map_cursor( p ), &*objects.begin() );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.items.emplace_back( rock, 1 );
    action.destination = bag;
    const int moves = you.get_moves();
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_INSERT_ITEM" ) ) );
    you.cancel_activity();
    CHECK( here.i_at( p ).size() == 1 );
    CHECK( you.get_moves() == moves );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( here.i_at( p ).empty() );
    CHECK( you.has_amount( itype_id( "rock" ), 1 ) );
    action.items.clear();
    action.items.emplace_back( bag, 1 );
    const int before = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == before );
    CHECK_FALSE( you.has_activity( activity_id( "ACT_INSERT_ITEM" ) ) );
}

TEST_CASE( "fp3d_navigation_hud_reads_native_route_without_advancing_simulation", "[fp3d][hud]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto before_rng = rng_get_engine();
    you.omt_path.clear();
    CHECK_FALSE( fp3d_hud::capture( you ).navigation_heading );
    you.omt_path.push_back( you.pos_abs_omt() + tripoint_rel_omt( 4, 0, 0 ) );
    const auto hud = fp3d_hud::capture( you );
    REQUIRE( hud.navigation_heading );
    CHECK( *hud.navigation_heading == Approx( 90 ) );
    CHECK( hud.navigation_distance == 4 );
    CHECK( hud.navigation_z == 0 );
    you.omt_path.clear();
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );
}

TEST_CASE( "fp3d_nearby_transfers_use_native_drop_and_move_activities", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    const auto north = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto south = you.pos_bub( here ) + tripoint_rel_ms::south;
    auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), north, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( north ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    here.add_item_or_charges( south, item( itype_id( "rock" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto objects = here.i_at( south );
    fp3d_inventory::operation move;
    move.kind = fp3d_inventory::operation_kind::place;
    move.items.emplace_back( item_location( map_cursor( south ), &*objects.begin() ), 1 );
    move.destination_tile = here.get_abs( north );
    move.to_vehicle = true;
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_MOVE_ITEMS" ) ) );
    process_activity( you );
    CHECK( here.i_at( south ).empty() );
    REQUIRE( cargo->items().size() == 1 );
    const auto model = fp3d_inventory::capture( you, here );
    const auto row = std::find_if( model.entries.begin(),
    model.entries.end(), []( const auto & entry ) {
        return entry.location.where_recursive() == item_location::type::vehicle;
    } );
    REQUIRE( row != model.entries.end() );
    move.items = { { row->location, 1 } };
    move.destination_tile = here.get_abs( south );
    move.to_vehicle = false;
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    process_activity( you );
    CHECK( cargo->items().empty() );
    CHECK( here.i_at( south ).size() == 1 );
    const auto knife = you.i_add( item( itype_id( "knife_combat" ) ) );
    move.items = { { knife, 1 } };
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    REQUIRE( you.has_activity( activity_id( "ACT_DROP" ) ) );
    process_activity( you );
    CHECK_FALSE( you.has_amount( itype_id( "knife_combat" ), 1 ) );
    CHECK( here.i_at( south ).size() == 2 );
    auto source = here.i_at( south );
    move.items = { { item_location( map_cursor( south ), &*source.begin() ), 1 } };
    item ammo( itype_id( "9mm" ), calendar::turn, 200 );
    item &stack = here.add_item_or_charges( south, ammo );
    const item_location stack_location( map_cursor( south ), &stack );
    move.items = { { stack_location, 2 } };
    move.destination_tile = here.get_abs( north );
    move.to_vehicle = true;
    REQUIRE( fp3d_inventory::execute( move, you, here ) );
    process_activity( you );
    REQUIRE( stack_location );
    CHECK( stack_location->charges == 198 );
    REQUIRE( cargo->items().size() == 1 );
    CHECK( cargo->items().begin()->charges == 2 );
    move.destination_tile = here.get_abs( north ) + tripoint_rel_ms::above;
    const int before = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( move, you, here ) );
    CHECK( you.get_moves() == before );
    CHECK( here.i_at( south ).size() == 3 );
}

TEST_CASE( "fp3d_recipe_catalogue_and_native_preselection_are_read_only", "[fp3d][crafting]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    // The test needs a known recipe, independent of autolearn-cache history.
    you.learn_recipe( &recipe_id( "cudgel_test_no_tools" ).obj() );
    const auto before_rng = rng_get_engine();
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto catalogue = fp3d_crafting::capture( you );
    REQUIRE_FALSE( catalogue.empty() );
    CHECK_FALSE( catalogue.front().name.empty() );
    CHECK_FALSE( fp3d_crafting::details( catalogue.front().id ).empty() );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    fp3d_inventory::operation choice;
    choice.kind = fp3d_inventory::operation_kind::native;
    choice.native_action = ACTION_CRAFT;
    choice.crafting_recipe = catalogue.front().id;
    fp3d_inventory::stage( choice );
    CHECK( fp3d_inventory::take_craft_recipe() == choice.crafting_recipe );
    CHECK_FALSE( fp3d_inventory::pending() );
    CHECK( fp3d_inventory::take_craft_recipe() == recipe_id() );
    fp3d_inventory::stage( choice );
    fp3d_inventory::clear_pending();
    CHECK( fp3d_inventory::take_craft_recipe() == recipe_id() );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
}

TEST_CASE( "fp3d_build_catalogue_is_read_only_and_missing_requirements_do_not_start_work",
           "[fp3d][construction]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto before_time = calendar::turn;
    const auto before_rng = rng_get_engine();
    const int before_moves = you.get_moves();
    const auto catalogue = fp3d_construction::catalogue();
    REQUIRE_FALSE( catalogue.empty() );
    const construction_group_str_id group( "build_log_wall" );
    REQUIRE( std::any_of( catalogue.begin(), catalogue.end(), [&]( const auto & row ) {
        return row.id == group;
    } ) );
    CHECK_FALSE( fp3d_construction::details( group ).empty() );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    fp3d_inventory::operation choice;
    choice.kind = fp3d_inventory::operation_kind::native;
    choice.native_action = ACTION_CONSTRUCT;
    choice.construction_group = group;
    fp3d_inventory::stage( choice );
    CHECK( fp3d_inventory::take_construction_group() == group );
    CHECK_FALSE( fp3d_inventory::pending() );
    CHECK( fp3d_inventory::take_construction_group().is_null() );
    fp3d_inventory::stage( choice );
    fp3d_inventory::clear_pending();
    CHECK( fp3d_inventory::take_construction_group().is_null() );
    CHECK_FALSE( fp3d_construction::begin( construction_group_str_id( "fp3d_missing_project" ) ) );
    CHECK_FALSE( fp3d_construction::begin( group ) );
    CHECK( rng_get_engine() == before_rng );
    CHECK( you.activity.is_null() );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    CHECK( here.ter( you.pos_bub( here ) ) == ter_str_id( "t_grass" ) );
}

TEST_CASE( "automatic_stow_only_moves_the_current_hand_into_a_fitting_pocket",
           "[fp3d][inventory][held_stow][auto_stow]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool old_mode = tracker.continuous_projection();
    tracker.set_continuous_projection( GENERATE( false, true ) );
    on_out_of_scope cleanup( [&] {
        tracker.set_continuous_projection( old_mode );
        fp3d_inventory::assign_slot( 3, item_location() );
        clear_avatar();
    } );
    const auto floor = you.pos_bub( here );
    fp3d_inventory::operation op;
    op.kind = fp3d_inventory::operation_kind::stow;
    std::string feedback;
    SECTION( "the entire stack and its hotbar binding follow the new location" ) {
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        const auto pack = you.top_items_loc().front();
        you.set_wielded_item( item( itype_id( "9mm" ), calendar::turn, 17 ) );
        const auto held = you.get_wielded_item();
        REQUIRE( held->count() == 17 );
        fp3d_inventory::assign_slot( 3, held );
        op.items.emplace_back( held, held->count() );
        REQUIRE( fp3d_inventory::execute( op, you, here, &feedback ) );
        CHECK( feedback.empty() );
        CHECK_FALSE( you.get_wielded_item() );
        const auto slot = fp3d_inventory::select_slot( 3, you, false );
        REQUIRE( slot );
        const auto stored = slot->items.front().first;
        REQUIRE( stored );
        CHECK( pack->has_item( *stored ) );
        CHECK( stored->count() == 17 );
        CHECK_FALSE( fp3d_inventory::execute( op, you, here, &feedback ) );
    }
    SECTION( "an empty bag cannot stow itself" ) {
        you.set_wielded_item( item( itype_id( "backpack" ) ) );
        const auto held = you.get_wielded_item();
        op.items.emplace_back( held, 1 );
        REQUIRE_FALSE( fp3d_inventory::execute( op, you, here, &feedback ) );
        CHECK( feedback == fp3d_ui::text( "No suitable pocket in your inventory.", "背包无合适位置" ) );
        CHECK( you.get_wielded_item() == held );
    }
    SECTION( "a long weapon stays held when all pockets are too short" ) {
        REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
        you.set_wielded_item( item( itype_id( "halberd" ) ) );
        const auto held = you.get_wielded_item();
        op.items.emplace_back( held, 1 );
        REQUIRE_FALSE( fp3d_inventory::execute( op, you, here, &feedback ) );
        CHECK( feedback == fp3d_ui::text( "No suitable pocket in your inventory.", "背包无合适位置" ) );
        CHECK( you.get_wielded_item() == held );
    }
    CHECK( here.i_at( floor ).empty() );
}

TEST_CASE( "fp3d_stow_wielded_item_in_selected_container", "[fp3d][inventory][held_stow]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( you.wear_item( item( itype_id( "backpack" ) ), false ) );
    const item_location backpack = you.top_items_loc().front();
    REQUIRE( backpack->get_all_contained_pockets().size() > 1 );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = backpack;
    REQUIRE( action.destination_pocket == -1 );

    SECTION( "The container header chooses an available pocket" ) {
        you.set_wielded_item( item( itype_id( "rock" ) ) );
        action.items.emplace_back( you.get_wielded_item(), 1 );
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        CHECK_FALSE( you.get_wielded_item() );
        CHECK( backpack->all_items_top().size() == 1 );
        CHECK( backpack->all_items_top().front()->typeId() == itype_id( "rock" ) );
    }
    SECTION( "An oversized held item stays in hand" ) {
        const auto tile = you.pos_bub( here );
        item &bottle = here.add_item_or_charges( tile, item( itype_id( "bottle_plastic" ) ) );
        action.destination = item_location( map_cursor( tile ), &bottle );
        you.set_wielded_item( item( itype_id( "scar_l" ) ) );
        const auto held = you.get_wielded_item();
        action.items.emplace_back( held, 1 );
        REQUIRE_FALSE( fp3d_inventory::execute( action, you, here ) );
        CHECK( you.activity.is_null() );
        CHECK( you.get_wielded_item() == held );
        CHECK( bottle.all_items_top().empty() );
    }
}

TEST_CASE( "fp3d_precise_pocket_survives_activity_reload_without_falling_back",
           "[fp3d][inventory][pockets]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    you.wear_item( item( itype_id( "backpack" ) ), false );
    auto bag = you.top_items_loc().front();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item( itype_id( "bottle_plastic" ) ) );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto stack = here.i_at( p );
    item_location bottle( map_cursor( p ), &*stack.begin() );
    auto pockets = bag->get_all_contained_pockets();
    REQUIRE( pockets.size() >= 2 );
    REQUIRE( pockets[1]->can_contain( *bottle ).success() );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = bag;
    action.destination_pocket = 1;
    action.items.emplace_back( bottle, 1 );
    const int before = you.get_moves();
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    const int selected_cost = you.activity.moves_total;
    you.cancel_activity();
    CHECK( you.get_moves() == before );
    CHECK( here.i_at( p ).size() == 1 );
    action.destination_pocket = -1;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.activity.moves_total == selected_cost );
    you.cancel_activity();
    action.destination_pocket = 1;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    std::ostringstream saved;
    JsonOut out( saved );
    you.activity.serialize( out );
    player_activity restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    you.activity = std::move( restored );
    REQUIRE( you.activity.values == std::vector<int> { 1 } );
    REQUIRE( you.activity.str_values.front() == "fp3d_target_pocket" );
    process_activity( you );
    CHECK( here.i_at( p ).empty() );
    CHECK( pockets[0]->empty() );
    REQUIRE( pockets[1]->size() == 1 );
    CHECK( pockets[1]->all_items_top().front()->typeId() == itype_id( "bottle_plastic" ) );
    here.add_item_or_charges( p, item( itype_id( "bottle_plastic" ) ) );
    stack = here.i_at( p );
    action.items = { { item_location( map_cursor( p ), &*stack.begin() ), 1 } };
    const int now = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == now );
    CHECK( here.i_at( p ).size() == 1 );
    CHECK( pockets[0]->empty() );
    action.destination_pocket = 999;
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.activity.is_null() );
    CHECK( here.i_at( p ).size() == 1 );

    action.destination_pocket = 0;
    action.items = { { item_location( bag, pockets[1]->all_items_top().front() ), 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( pockets[1]->empty() );
    CHECK( pockets[0]->size() == 1 );
    CHECK( here.i_at( p ).size() == 1 );
    action.items = { { item_location( bag, pockets[0]->all_items_top().front() ), 1 } };
    const int after_transfer = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == after_transfer );
}

TEST_CASE( "nearby source icon transfers keep the requested destination strict",
           "[fp3d][inventory][container_icon_transfer]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    const auto source = feet + tripoint_rel_ms::west;
    const auto destination = feet + tripoint_rel_ms::east;
    here.furn_set( source, furn_str_id( "f_locker" ) );
    here.furn_set( destination, furn_str_id( "f_locker" ) );
    item &stone = here.add_item_or_charges( source, item( itype_id( "rock" ) ) );
    item &bandages = here.add_item_or_charges( source, item( itype_id( "bandages" ) ) );
    REQUIRE_FALSE( stone.is_null() );
    REQUIRE_FALSE( bandages.is_null() );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );

    const auto before = fp3d_inventory::capture( you, here, std::nullopt, true );
    CHECK( std::any_of( before.groups.begin(), before.groups.end(), [&]( const auto &group ) {
        return group.tile == here.get_abs( destination ) && group.entries.empty() &&
               group.source_sprite == "f_locker";
    } ) );

    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::place;
    action.destination_tile = here.get_abs( destination );
    action.strict_destination = true;
    action.best_effort = true;
    action.items = { { item_location( map_cursor( source ), &stone ), 1 },
                     { item_location( map_cursor( source ), &bandages ), 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( here.i_at( source ).empty() );
    REQUIRE( here.i_at( destination ).size() == 2 );

    auto locker_contents = here.i_at( destination );
    action.items = { { item_location( map_cursor( destination ), &*locker_contents.begin() ), 1 } };
    action.best_effort = false;
    action.destination_tile = here.get_abs( feet );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.activity.str_values == std::vector<std::string>{ "fp3d_keep_unmoved_items" } );
    process_activity( you );
    CHECK( here.i_at( destination ).size() == 1 );
    CHECK( here.i_at( feet ).size() == 1 );

    const auto cart_tile = feet + tripoint_rel_ms::north;
    auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), cart_tile, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( cart_tile ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    item &oversize = here.add_item_or_charges( source, item( itype_id( "arc_furnace" ) ) );
    REQUIRE_FALSE( oversize.is_null() );
    REQUIRE( cargo->items().amount_can_fit( oversize ) == 0 );
    const item_location oversized_loc( map_cursor( source ), &oversize );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    action.items = { { oversized_loc, 1 } };
    action.destination_tile = here.get_abs( cart_tile );
    action.to_vehicle = true;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );
    CHECK( oversized_loc );
    CHECK( cargo->items().empty() );
    CHECK( here.i_at( cart_tile ).empty() );
}

TEST_CASE( "fp3d_batch_vehicle_transfer_does_not_drop_items_that_cannot_fit",
           "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    const auto destination = origin + tripoint_rel_ms::north;
    you.setpos( here, origin );
    auto *cart = here.add_vehicle( vproto_id( "shopping_cart" ), destination, 0_degrees, 100, 0 );
    REQUIRE( cart );
    const auto cargo = here.veh_at( destination ).cargo();
    REQUIRE( cargo );
    cargo->items().clear();
    item &large = here.add_item_or_charges( origin, item( itype_id( "arc_furnace" ) ) );
    item &small = here.add_item_or_charges( origin, item( itype_id( "bandages" ) ) );
    REQUIRE_FALSE( large.is_null() );
    REQUIRE_FALSE( small.is_null() );
    REQUIRE( cargo->items().amount_can_fit( large ) == 0 );
    REQUIRE( cargo->items().amount_can_fit( small ) >= 1 );
    const item_location large_loc( map_cursor( origin ), &large );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );

    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::place;
    action.destination_tile = here.get_abs( destination );
    action.to_vehicle = true;
    action.best_effort = true;
    action.items = { { large_loc, 1 }, { item_location( map_cursor( origin ), &small ), 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );

    CHECK( large_loc );
    CHECK( here.i_at( origin ).size() == 1 );
    CHECK( here.i_at( destination ).empty() );
    REQUIRE( cargo->items().size() == 1 );
    CHECK( cargo->items().begin()->typeId() == itype_id( "bandages" ) );
}

TEST_CASE( "live_corpse_loot_expands_in_solo_and_guest_inventory",
           "[fp3d][inventory][corpse_loot]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    auto &here = get_map();
    auto &you = get_avatar();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    auto body = item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn );
    const itype_id loot_type( "rock" );
    const itype_id dissection_type( "2x4" );
    body.force_insert_item( item( loot_type ), pocket_type::CONTAINER );
    body.force_insert_item( item( dissection_type ), pocket_type::CORPSE );
    auto &corpse = here.add_item_or_charges( feet, body );
    item_location owner( map_cursor( feet ), &corpse );
    const auto loot = corpse.all_items_top( pocket_type::CONTAINER );
    const auto dissection = corpse.all_items_top( pocket_type::CORPSE );
    REQUIRE( loot.size() == 1 );
    REQUIRE( dissection.size() == 1 );
    CHECK( fp3d_inventory::accessible( item_location( owner, loot.front() ), you, here ) );
    CHECK_FALSE( realtime::open_storage_root( item_location( owner, dissection.front() ) ) );
    CHECK( realtime::insertion_pocket( you, owner, item( loot_type ), -1 ) == -1 );
    const auto tile = here.get_abs( feet );
    for( const bool pickup : { false, true } ) {
        CAPTURE( pickup );
        const auto view = fp3d_inventory::capture( you, here,
                          pickup ? std::optional<tripoint_abs_ms>( tile ) : std::nullopt, pickup );
        const auto pocket = std::find_if( view.groups.begin(), view.groups.end(),
        [&]( const auto &group ) { return group.container == owner; } );
        REQUIRE( pocket != view.groups.end() );
        REQUIRE( pocket->entries.size() == 1 );
        CHECK( view.entries[pocket->entries.front()].location->typeId() == loot_type );
    }

    using namespace fp3d_multiplayer;
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setpos( here, feet );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    for( const bool pickup : { false, true } ) {
        CAPTURE( pickup );
        inventory_session server;
        const std::string request = pickup ?
                                    "{\"verb\":\"browse\",\"x\":" + std::to_string( tile.x() ) +
                                    ",\"y\":" + std::to_string( tile.y() ) +
                                    ",\"z\":" + std::to_string( tile.z() ) + "}" : "open";
        inventory_snapshot menu;
        REQUIRE( menu.read( server.handle( guest, here, request ) ) );
        const auto remote = std::find_if( menu.details.begin(), menu.details.end(),
        []( const auto &detail ) { return detail.sprite == "corpse"; } );
        REQUIRE( remote != menu.details.end() );
        REQUIRE( remote->pockets.size() == 1 );
        const auto &pocket = menu.view.groups[remote->pockets.front()];
        REQUIRE( pocket.entries.size() == 1 );
        REQUIRE( server.items.at( pocket.entries.front() ) );
        CHECK( server.items.at( pocket.entries.front() )->typeId() == loot_type );
        CHECK( fp3d_inventory::accessible( server.items.at( pocket.entries.front() ), guest, here ) );
    }
}

TEST_CASE( "realtime_inventory_insertion_obeys_open_pockets_and_live_counts",
           "[fp3d][inventory][realtime_single_work]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] { tracker.set_continuous_projection( previous ); } );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    const auto target = feet + tripoint_rel_ms::north;
    auto can = here.add_item_or_charges_ret_loc( target,
               item( itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
    REQUIRE( can );
    const auto pockets = can->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    const itype_id sample( "test_solid_1ml" );
    auto source = here.add_item_or_charges_ret_loc( feet, item( sample, calendar::turn, 400 ) );
    REQUIRE( source );
    REQUIRE( source->count() == 400 );
    source->realtime_item_id = 701;
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = can;
    action.items = { { source, 300 } };
    const auto seal = [&]( int index ) {
        REQUIRE( pockets[index]->insert_item( item( sample, calendar::turn, 1 ) ).success() );
        REQUIRE( pockets[index]->seal() );
    };
    SECTION( "automatic stow never traverses a sealed outer pocket" ) {
        item jug( itype_id( "test_watertight_open_sealed_container_1L" ) );
        REQUIRE( you.wield( jug ) );
        auto held = you.get_wielded_item();
        REQUIRE( held );
        auto *outer = held->get_all_contained_pockets().front();
        const auto added = outer->insert_item( item( itype_id( "bottle_plastic_pill_supplement" ) ) );
        REQUIRE( added.success() );
        const auto *inner = added.value()->get_all_contained_pockets().front();
        const auto available = [&]( const item_pocket *pocket ) {
            const auto all = you.get_all_pocket_with_parent();
            return std::any_of( all.begin(), all.end(), [&]( const auto &entry ) {
                return entry.pocket_ptr == pocket;
            } );
        };
        REQUIRE( available( outer ) );
        REQUIRE( available( inner ) );
        REQUIRE( outer->seal() );
        CHECK_FALSE( available( outer ) );
        CHECK_FALSE( available( inner ) );
        tracker.set_continuous_projection( false );
        CHECK( available( inner ) );
    }
    SECTION( "automatic stow excludes a worn open jug" ) {
        const auto worn = you.wear_item( item( itype_id( "test_watertight_open_sealed_container_1L" ) ),
                                        false, false );
        REQUIRE( worn );
        const auto *pocket = ( **worn ).get_all_contained_pockets().front();
        const auto all = you.get_all_pocket_with_parent();
        CHECK_FALSE( std::any_of( all.begin(), all.end(), [&]( const auto &entry ) {
            return entry.pocket_ptr == pocket;
        } ) );
    }
    SECTION( "pickup cannot extract a previously visible item through a resealed pocket" ) {
        you.wear_item( item( itype_id( "backpack" ) ), false );
        REQUIRE( pockets[0]->insert_item( item( sample, calendar::turn, 8 ) ).success() );
        item_location nested( can, pockets[0]->all_items_top().front() );
        fp3d_inventory::operation pickup;
        pickup.items = { { nested, 3 } };
        REQUIRE( fp3d_inventory::execute( pickup, you, here ) );
        REQUIRE( pockets[0]->seal() );
        CHECK_FALSE( fp3d_inventory::accessible( nested, you, here ) );
        process_activity( you );
        REQUIRE( pockets[0]->sealed() );
        REQUIRE( nested );
        CHECK( nested->count() == 8 );
        CHECK( you.charges_of( sample ) == 0 );
    }
    SECTION( "partial pickup does not clone a stack ID into carried storage" ) {
        you.wear_item( item( itype_id( "backpack" ) ), false );
        fp3d_inventory::operation pickup;
        pickup.items = { { source, 5 } };
        REQUIRE( fp3d_inventory::execute( pickup, you, here ) );
        process_activity( you );
        REQUIRE( source );
        CHECK( source->count() == 395 );
        CHECK( source->realtime_item_id == 701 );
        const auto view = fp3d_inventory::capture( you, here );
        int carried = 0;
        for( const auto &entry : view.entries ) {
            if( !entry.nearby && entry.location && entry.location->typeId() == sample ) {
                carried += entry.location->count();
                CHECK( entry.location->realtime_item_id != 701 );
            }
        }
        CHECK( carried == 5 );
    }
    SECTION( "a pocket liable to spill must be on the ground or held" ) {
        you.wear_item( item( itype_id( "backpack" ) ), false );
        const auto carried = you.try_add( item( can->typeId() ) );
        REQUIRE( carried );
        REQUIRE( carried.has_parent() );
        action.destination = carried;
        std::string why;
        CHECK_FALSE( fp3d_inventory::can_insert( action, you, here, why ) );
        CHECK_FALSE( why.empty() );
        CHECK( source->count() == 400 );
    }
    SECTION( "an automatic drop can fill multiple open pockets without cloning the source ID" ) {
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        REQUIRE( source );
        CHECK( source->charges == 100 );
        CHECK( source->realtime_item_id == 701 );
        int total = 0;
        for( auto *pocket : pockets ) {
            REQUIRE( pocket->size() == 1 );
            const item *stack = pocket->all_items_top().front();
            CHECK( stack->realtime_item_id == 0 );
            total += stack->charges;
        }
        CHECK( total == 300 );
    }
    SECTION( "sealed sibling stays sealed while the open pocket fills" ) {
        seal( 0 );
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        REQUIRE( source );
        REQUIRE( pockets[0]->sealed() );
        CHECK( pockets[0]->all_items_top().front()->count() == 1 );
        REQUIRE( pockets[1]->size() == 1 );
        CHECK( pockets[1]->all_items_top().front()->count() == 250 );
        CHECK( source->count() == 150 );
    }
    SECTION( "an explicit drop never uses the other pocket" ) {
        action.destination_pocket = 1;
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        process_activity( you );
        CHECK( pockets[0]->empty() );
        REQUIRE( pockets[1]->size() == 1 );
        CHECK( pockets[1]->all_items_top().front()->realtime_item_id == 0 );
        REQUIRE( source );
        CHECK( source->count() == 150 );
    }
    SECTION( "the last pocket closes before the activity commits" ) {
        seal( 0 );
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        seal( 1 );
        process_activity( you );
        REQUIRE( source );
        CHECK( source->count() == 400 );
        CHECK( pockets[0]->sealed() );
        CHECK( pockets[1]->sealed() );
        std::string why;
        CHECK_FALSE( fp3d_inventory::can_insert( action, you, here, why ) );
        CHECK_FALSE( why.empty() );
    }
    SECTION( "a smaller supply cannot produce missing units" ) {
        REQUIRE( fp3d_inventory::execute( action, you, here ) );
        source->charges = 12;
        process_activity( you );
        REQUIRE( source );
        CHECK( source->count() == 12 );
        CHECK( pockets[0]->empty() );
        CHECK( pockets[1]->empty() );
    }
}

TEST_CASE( "realtime_placement_rechecks_destination_and_stack_before_removal",
           "[fp3d][inventory][realtime_single_work]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    on_out_of_scope restore( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    you.setpos( here, feet );
    const auto target = feet + tripoint_rel_ms::east;
    auto source = here.add_item_or_charges_ret_loc( feet,
                  item( itype_id( "test_solid_1ml" ), calendar::turn, 40 ) );
    REQUIRE( source );
    source->realtime_item_id = 702;
    fp3d_inventory::operation move;
    move.kind = fp3d_inventory::operation_kind::place;
    move.destination_tile = here.get_abs( target );
    move.strict_destination = true;
    move.items = { { source, 12 } };
    const auto begin = [&] {
        here.build_map_cache( 0, true );
        here.update_visibility_cache( 0 );
        REQUIRE( fp3d_inventory::execute( move, you, here ) );
        REQUIRE( you.has_activity( activity_id( "ACT_MOVE_ITEMS" ) ) );
    };
    SECTION( "partial and whole transfers preserve distinct identities" ) {
        const bool whole = GENERATE( true, false );
        if( whole ) {
            move.items.front().second = 40;
        }
        begin();
        process_activity( you );
        auto stack = here.i_at( target );
        REQUIRE( stack.size() == 1 );
        CHECK( stack.begin()->charges == ( whole ? 40 : 12 ) );
        CHECK( stack.begin()->realtime_item_id == ( whole ? 702 : 0 ) );
        if( whole ) {
            CHECK_FALSE( source );
        } else {
            REQUIRE( source );
            CHECK( source->charges == 28 );
            CHECK( source->realtime_item_id == 702 );
        }
    }
    SECTION( "changed ground destination" ) {
        SECTION( "the destination locker was removed" ) {
            here.furn_set( target, furn_str_id( "f_locker" ) );
            begin();
            here.furn_set( target, furn_str_id( "f_null" ) );
        }
        SECTION( "an offset cannot follow the player" ) {
            begin();
            you.setpos( here, feet + tripoint_rel_ms::north );
        }
        process_activity( you );
        REQUIRE( source );
        CHECK( source->charges == 40 );
        CHECK( here.i_at( target ).empty() );
        CHECK( here.i_at( target + tripoint_rel_ms::north ).empty() );
    }
    SECTION( "cargo needs both the original vehicle and the original part" ) {
        auto *car = here.add_vehicle( vproto_id( "shopping_cart" ), target, 0_degrees, 100, 0 );
        REQUIRE( car );
        const auto cargo = here.veh_at( target ).cargo();
        REQUIRE( cargo );
        cargo->items().clear();
        move.to_vehicle = true;
        car->realtime_entity_id = 703;
        begin();
        SECTION( "the original bay accepts the requested amount" ) {
            process_activity( you );
            REQUIRE( cargo->items().size() == 1 );
            CHECK( cargo->items().begin()->charges == 12 );
            CHECK( cargo->items().begin()->realtime_item_id == 0 );
            REQUIRE( source );
            CHECK( source->charges == 28 );
        }
        SECTION( "changed bay" ) {
            SECTION( "the part is replaced at the same mount" ) {
                car->part( cargo->part_index() ).realtime_part_id = ++car->realtime_last_part;
            }
            SECTION( "the chassis changes but the part number matches" ) {
                car->realtime_entity_id = 704;
            }
            process_activity( you );
            CHECK( cargo->items().empty() );
            REQUIRE( source );
            CHECK( source->charges == 40 );
        }
    }
    SECTION( "a stack consumed before placement is skipped without a debug popup" ) {
        begin();
        source.remove_item();
        process_activity( you );
        CHECK( here.i_at( target ).empty() );
    }
}

TEST_CASE( "fp3d_batch_insert_leaves_items_that_no_longer_fit_and_continues",
           "[fp3d][inventory][pockets]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms origin( 65, 65, 0 );
    you.setpos( here, origin );
    const auto spawn = [&]( const tripoint_bub_ms &position, const char *id ) {
        auto &object = here.add_item_or_charges( position, item( itype_id( id ) ) );
        return item_location( map_cursor( position ), &object );
    };
    auto can = spawn( origin, "test_watertight_open_sealed_multipocket_container_2x250ml" );
    auto first = spawn( origin + tripoint_rel_ms::north, "bandages" );
    auto rock = spawn( origin + tripoint_rel_ms::east, "rock" );
    auto last = spawn( origin + tripoint_rel_ms::south, "bandages" );
    auto oversized = spawn( origin + tripoint_rel_ms::west, "backpack" );
    auto pockets = can->get_all_contained_pockets();
    REQUIRE( pockets.size() == 2 );
    REQUIRE( pockets[0]->can_contain( *rock ).success() );
    REQUIRE_FALSE( pockets[0]->can_contain( *oversized ).success() );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );

    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = can;
    action.destination_pocket = 0;
    action.best_effort = true;
    action.items = { { oversized, 1 }, { first, 1 }, { rock, 1 }, { last, 1 } };
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    process_activity( you );

    CHECK( here.i_at( origin + tripoint_rel_ms::west ).size() == 1 );
    CHECK( here.i_at( origin + tripoint_rel_ms::east ).size() == 1 );
    CHECK( here.i_at( origin + tripoint_rel_ms::north ).empty() );
    CHECK( here.i_at( origin + tripoint_rel_ms::south ).empty() );
    CHECK( pockets[0]->size() == 2 );
    CHECK( pockets[1]->empty() );
}

TEST_CASE( "fp3d_precise_pocket_keeps_partial_charges_and_revalidates_target",
           "[fp3d][inventory][pockets]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.add_item_or_charges( p, item(
                                  itype_id( "test_watertight_open_sealed_multipocket_container_2x250ml" ) ) );
    auto stack = here.i_at( p );
    item_location can( map_cursor( p ), &*stack.begin() );
    auto pockets = can->get_all_contained_pockets();
    REQUIRE( pockets.size() >= 2 );
    pockets[0]->unseal();
    pockets[1]->unseal();
    item ammo( itype_id( "9mm" ), calendar::turn, 200 );
    const auto q = you.pos_bub( here );
    here.add_item_or_charges( q, ammo );
    const auto large_pos = q + tripoint_rel_ms::east;
    here.add_item_or_charges( large_pos, item( itype_id( "backpack" ) ) );
    auto source_stack = here.i_at( q );
    item_location source( map_cursor( q ), &*source_stack.begin() );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    auto large_stack = here.i_at( large_pos );
    item_location oversized( map_cursor( large_pos ), &*large_stack.begin() );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::insert;
    action.destination = can;
    action.destination_pocket = 1;
    action.items.emplace_back( source, 200 );
    fp3d_inventory::operation rejected = action;
    rejected.items = { { oversized, 1 } };
    std::string insert_error;
    CHECK_FALSE( fp3d_inventory::can_insert( rejected, you, here, insert_error ) );
    CHECK_FALSE( insert_error.empty() );
    const int moves_before_rejection = you.get_moves();
    CHECK_FALSE( fp3d_inventory::execute( rejected, you, here, &insert_error ) );
    CHECK( you.get_moves() == moves_before_rejection );
    CHECK( you.activity.is_null() );
    CHECK( oversized );
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    SECTION( "partial_transfer_only_uses_selected_pocket" ) {
        process_activity( you );
        CHECK( pockets[0]->empty() );
        REQUIRE( pockets[1]->size() == 1 );
        const int moved = pockets[1]->all_items_top().front()->charges;
        CHECK( moved > 0 );
        CHECK( moved < 200 );
        REQUIRE( source );
        CHECK( source->charges + moved == 200 );
    }
    SECTION( "sealed_after_scheduling_does_not_redirect_items" ) {
        ammo.charges = 1;
        REQUIRE( pockets[1]->insert_item( ammo ).success() );
        REQUIRE( pockets[1]->seal() );
        process_activity( you );
        CHECK( pockets[0]->empty() );
        REQUIRE( source );
        CHECK( source->charges == 200 );
        CHECK( pockets[1]->all_items_top().front()->charges == 1 );
    }
    SECTION( "removed_destination_leaves_source_intact" ) {
        can.remove_item();
        process_activity( you );
        REQUIRE( source );
        CHECK( source->charges == 200 );
        CHECK( you.activity.is_null() );
    }
}


TEST_CASE( "multiplayer_quick_pickup_distinguishes_zero_one_and_multiple_items",
           "[fp3d][inventory][guest_quick_pickup]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar guest;
    guest.set_body();
    guest.normalize();
    map &here = get_map();
    const tripoint_bub_ms feet( 65, 65, 0 );
    const tripoint_bub_ms next( 66, 65, 0 );
    guest.setpos( here, feet );
    REQUIRE( guest.wear_item( item( itype_id( "backpack" ) ), false ) );
    fp3d_inventory::hotbar bar;
    const fp3d_inventory::scoped_hotbar use( bar );
    here.build_map_cache( 0, true );
    here.update_visibility_cache( 0 );
    fp3d_multiplayer::inventory_session server;
    const auto ask = [&]( const std::string &request ) {
        server.next_request = {};
        return server.handle( guest, here, request );
    };

    REQUIRE( here.add_item_or_charges_ret_loc( tripoint_bub_ms( 69, 65, 0 ),
             item( itype_id( "rock" ) ) ) );
    CHECK( ask( "quick_pickup:1" ) == "nearby:1:" + std::string( _( "There is nothing to pick up." ) ) );
    CHECK( server.revision == 0 );
    CHECK( ask( "quick_pickup:not-a-serial" ).empty() );

    item bag( itype_id( "backpack" ) );
    REQUIRE( bag.put_in( item( itype_id( "rock" ) ), pocket_type::CONTAINER ).success() );
    const auto ground_bag = here.add_item_or_charges_ret_loc( feet, bag );
    REQUIRE( ground_bag );
    // The item inside the bag must not turn a single pickup into multiple items.
    const auto offered = ask( "nearby_pickup:2" );
    REQUIRE( offered.compare( 0, 9, "nearby:2:" ) == 0 );
    fp3d_multiplayer::inventory_snapshot browse;
    REQUIRE( browse.read( offered.substr( 9 ) ) );
    CHECK( ground_bag );
    CHECK( ask( "quick_pickup:3" ) == "nearby:3:" );
    CHECK_FALSE( ground_bag );

    const auto first = here.add_item_or_charges_ret_loc( feet, item( itype_id( "rock" ) ) );
    const auto second = here.add_item_or_charges_ret_loc( next, item( itype_id( "rock" ) ) );
    REQUIRE( first );
    REQUIRE( second );
    const auto response = ask( "quick_pickup:4" );
    REQUIRE( response.compare( 0, 9, "nearby:4:" ) == 0 );
    fp3d_multiplayer::inventory_snapshot panel;
    REQUIRE( panel.read( response.substr( 9 ) ) );
    CHECK( first );
    CHECK( second );
    CHECK( std::count_if( panel.view.entries.begin(), panel.view.entries.end(), []( const auto &entry ) {
        return entry.nearby;
    } ) == 2 );
}

#endif
