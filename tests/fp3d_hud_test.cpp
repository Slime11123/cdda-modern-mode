#include "weapon_guard.h"
#include "fp3d_hud.h"
#include "fp3d_realtime_range.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <algorithm>
#include <sstream>

#include "avatar.h"
#include "bodypart.h"
#include "calendar.h"
#include "cata_catch.h"
#include "catacharset.h"
#include "cata_scope_helpers.h"
#include "creature_tracker.h"
#include "debug.h"
#include "display.h"
#include "item.h"
#include "json.h"
#include "json_loader.h"
#include "effect.h"
#include "output.h"
#include "options.h"
#include "options_helpers.h"
#include "player_activity.h"
#include "fp3d_aim_reticle_sdl.h"
#include "fp3d_entry.h"
#include "fp3d_modern_ui.h"
#include "fp3d_snapshot.h"
#include "fp3d_targeting.h"
#include "map.h"
#include "map_helpers.h"
#include "player_helpers.h"
#include "rng.h"
#include "translations.h"

TEST_CASE( "fp3d_activity_hud_uses_native_moves_and_unknown_wait_duration", "[fp3d][activity_hud]" )
{
    avatar &you = get_avatar();
    map &here = get_map();
    clear_avatar();
    on_out_of_scope reset( [&]() { you.activity = player_activity(); } );
    CHECK_FALSE( fp3d_hud::activity_status( you, here ) );

    you.activity = player_activity( activity_id( "ACT_WAIT" ), to_moves<int>( 5_minutes ) );
    you.activity.moves_left = to_moves<int>( 3_minutes );
    const auto timed = fp3d_hud::activity_status( you, here );
    REQUIRE( timed );
    REQUIRE( timed->progress );
    CHECK( *timed->progress == Approx( .4f ) );
    CHECK( timed->remaining == to_string_clipped( 3_minutes ) );
    CHECK( timed->can_cancel );

    you.activity = player_activity( activity_id( "ACT_WAIT_WEATHER" ), to_moves<int>( 5_minutes ) );
    const auto conditional = fp3d_hud::activity_status( you, here );
    REQUIRE( conditional );
    CHECK_FALSE( conditional->progress );
    CHECK( conditional->remaining.empty() );
}

TEST_CASE( "fp3d_realtime_hud_preserves_concurrent_warnings", "[fp3d][status_meters]" )
{
    clear_map();
    clear_avatar();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const efftype_id bleed( "bleed" );
    restore_on_out_of_scope restore_oxygen( you.oxygen );
    on_out_of_scope cleanup( [&] {
        you.remove_effect( bleed );
        you.set_underwater( false );
        tracker.set_continuous_projection( previous );
    } );
    tracker.set_continuous_projection( true );
    you.set_underwater( true );
    you.oxygen = 0;
    you.add_effect( bleed, 5_minutes, body_part_arm_l.id() );
    const auto hud = fp3d_hud::capture( you );
    REQUIRE( hud.warnings.size() == 2 );
    CHECK( hud.warnings.front().find( "0%" ) != std::string::npos );
    CHECK( fp3d_hud::warning_rows( hud, 80 ).size() == 1 );
    const auto narrow = fp3d_hud::warning_rows( hud, 8 );
    REQUIRE( narrow.size() == 2 );
    CHECK( utf8_width( narrow.front() ) <= 8 );
    CHECK( utf8_width( narrow.back() ) <= 8 );
    you.set_underwater( false );
    CHECK( fp3d_hud::capture( you ).warnings.size() == 1 );
    tracker.set_continuous_projection( false );
    CHECK( fp3d_hud::capture( you ).warnings.empty() );
}

TEST_CASE( "fp3d_sleep_hud_respects_the_authority_and_narcosis", "[fp3d][activity_hud]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const efftype_id narcosis( "narcosis" );
    on_out_of_scope cleanup( [&] {
        you.remove_effect( narcosis );
        you.remove_effect( efftype_id( "sleep" ) );
        tracker.set_continuous_projection( previous );
        fp3d_hud::set_realtime_activity_time( std::nullopt );
    } );
    tracker.set_continuous_projection( true );
    you.fall_asleep( 1_hours );
    fp3d_hud::set_realtime_activity_time( std::nullopt, 1 );
    const auto normal = fp3d_hud::activity_status( you, get_map() );
    REQUIRE( normal );
    CHECK( normal->can_cancel );
    fp3d_hud::set_realtime_activity_time( std::nullopt, 8 );
    const auto fast = fp3d_hud::activity_status( you, get_map() );
    REQUIRE( fast );
    CHECK( fast->title == normal->title + " ×8" );
    you.add_effect( narcosis, 1_hours );
    const auto forced = fp3d_hud::activity_status( you, get_map() );
    REQUIRE( forced );
    CHECK_FALSE( forced->can_cancel );
    tracker.set_continuous_projection( false );
    const auto classic = fp3d_hud::activity_status( you, get_map() );
    REQUIRE( classic );
    CHECK( classic->title == normal->title );
    CHECK_FALSE( classic->can_cancel );
}

TEST_CASE( "fp3d_realtime_hud_tracks_staged_activity_progress", "[fp3d][activity_hud]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope cleanup( [&] {
        you.activity = player_activity();
        you.remove_effect( efftype_id( "sleep" ) );
        tracker.set_continuous_projection( previous );
    } );
    tracker.set_continuous_projection( true );
    const std::string id = GENERATE( "ACT_ATM", "ACT_BASH", "ACT_CBM_SURGERY", "ACT_GENERIC_EOC",
                                     "ACT_OPERATION" );
    const bool operation = id == "ACT_CBM_SURGERY" || id == "ACT_OPERATION";
    on_out_of_scope reset_timer( [] { fp3d_hud::set_realtime_activity_time( std::nullopt ); } );
    if( operation ) {
        you.add_effect( efftype_id( "sleep" ), 1_minutes );
        fp3d_hud::set_realtime_activity_time( std::chrono::milliseconds( 1500 ), 8 );
    }
    const bool manual = id == "ACT_ATM" || id == "ACT_BASH";
    you.activity = player_activity( activity_id( id ), 1000 );
    if( manual ) {
        you.activity.str_values.push_back( id == "ACT_ATM" ? "realtime_atm" : "realtime_bash" );
    }
    you.activity.moves_left = 750;
    const auto view = fp3d_hud::activity_status( you, get_map() );
    REQUIRE( view );
    REQUIRE( view->progress );
    CHECK( *view->progress == Approx( .25f ) );
    CHECK( view->can_cancel == manual );
    if( operation ) {
        CHECK( view->sleeping );
        CHECK( view->remaining.find( "1.5" ) != std::string::npos );
    }
}

TEST_CASE( "fp3d_nearby_volume_is_realtime_only", "[fp3d][status_meters]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    restore_on_out_of_scope restore_volume( you.volume );
    on_out_of_scope restore_mode( [&] {
        tracker.set_continuous_projection( previous );
    } );
    tracker.set_continuous_projection( true );
    you.volume = 37;
    const auto live = fp3d_hud::capture( you );
    CHECK( live.nearby_sound.find( "37" ) != std::string::npos );
    CHECK( live.status_entries.size() == ( fp3d_modern_ui::magiclysm_enabled() ? 6u : 5u ) );
    tracker.set_continuous_projection( false );
    CHECK( fp3d_hud::capture( you ).nearby_sound.empty() );
}

TEST_CASE( "fp3d_status_hud_shows_base_and_mod_meters", "[fp3d][status_meters]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    you.set_stamina( you.get_stamina_max() );
    you.set_pain( 0 );
    you.set_hunger( 0 );
    you.set_thirst( 0 );
    const auto full = fp3d_hud::capture( you );
    REQUIRE( full.status_entries.size() == ( fp3d_modern_ui::magiclysm_enabled() ? 6u : 5u ) );
    CHECK_FALSE( full.movement_mode.empty() );
    CHECK( full.status_entries[0].fill == Approx( 1.f ) );
    CHECK( full.status_entries[1].fill == Approx( 0.f ) );
    CHECK( full.status_entries[2].fill == Approx( 1.f ) );
    CHECK( full.status_entries[3].fill == Approx( 1.f ) );
    CHECK( full.status_entries[4].fill > 0.f );

    you.set_stamina( you.get_stamina_max() / 2 );
    you.set_pain( 50 );
    you.set_hunger( 150 );
    you.set_thirst( 260 );
    const auto changed = fp3d_hud::capture( you );
    REQUIRE( changed.status_entries.size() == ( fp3d_modern_ui::magiclysm_enabled() ? 6u : 5u ) );
    CHECK( changed.status_entries[0].fill < full.status_entries[0].fill );
    CHECK( changed.status_entries[1].fill > full.status_entries[1].fill );
    CHECK( changed.status_entries[2].fill == Approx( .5f ) );
    CHECK( changed.status_entries[3].fill < full.status_entries[3].fill );
}


TEST_CASE( "fp3d_hud_log_uses_available_rows_and_preserves_long_messages", "[fp3d][hud]" )
{
    using entry = fp3d_hud::data::message_entry;
    const std::string long_line( 150, 'x' );
    const std::vector<entry> messages{ { "old", c_red }, { long_line, c_yellow },
        { "最新消息", c_green } };
    const auto wide = fp3d_hud::message_rows( messages, 160, 6 );
    REQUIRE( wide.size() == 3 );
    CHECK( wide[1].text == long_line );
    CHECK( wide[1].color == c_yellow );
    const auto narrow = fp3d_hud::message_rows( messages, 30, 3 );
    REQUIRE( narrow.size() == 3 );
    CHECK( narrow.back().text == "最新消息" );
    CHECK( narrow.back().color == c_green );
    CHECK( narrow.front().text != "old" );
    for( const auto &row : narrow ) {
        CHECK( utf8_width( row.text ) <= 30 );
    }
    std::vector<entry> history;
    for( int i = 0; i < 12; ++i ) {
        history.push_back( { std::to_string( i ), c_white } );
    }
    const auto filled = fp3d_hud::message_rows( history, 80, 6 );
    REQUIRE( filled.size() == 6 );
    CHECK( filled.front().text == "6" );
    CHECK( filled.back().text == "11" );
    CHECK( fp3d_hud::message_rows( messages, 0, 6 ).empty() );
    CHECK( fp3d_hud::message_rows( messages, 80, 0 ).empty() );
}

TEST_CASE( "fp3d_hud_panel_options_use_only_quarter_size_steps", "[fp3d][hud][options]" )
{
    for( const auto &panel : fp3d_hud::panel_settings ) {
        CAPTURE( panel.option );
        override_option restore( panel.option, "100" );
        auto &option = get_options().get_option( panel.option );
        CHECK( get_option<int>( panel.option ) == 100 );
        option.setValue( std::string( "25" ) );
        for( int percent = 25; percent <= 200; percent += 25 ) {
            CHECK( get_option<int>( panel.option ) == percent );
            option.setNext();
        }
        CHECK( get_option<int>( panel.option ) == 25 );
        // Exercise the same JSON serialization and loading used by options.json.
        option.setValue( std::string( "200" ) );
        std::ostringstream stored;
        JsonOut output( stored );
        get_options().serialize( output );
        const JsonArray saved = json_loader::from_string( stored.str() );
        bool found = false;
        for( const JsonObject row : saved ) {
            row.allow_omitted_members();
            if( row.get_string( "name" ) == panel.option ) {
                found = true;
                CHECK( row.get_string( "value" ) == "200" );
                option.setValue( std::string( "100" ) );
                const JsonArray reload = json_loader::from_string( string_format(
                                             "[{\"name\":\"%s\",\"value\":\"%s\"}]", panel.option, row.get_string( "value" ) ) );
                get_options().deserialize( reload );
                CHECK( get_option<int>( panel.option ) == 200 );
            }
        }
        CHECK( found );
    }
}

TEST_CASE( "fp3d_hud_inspects_only_the_currently_visible_target", "[fp3d][hud]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto near = you.pos_bub( here ) + tripoint_rel_ms::north;
    const auto far = near + tripoint_rel_ms::north;
    here.ter_set( near, ter_str_id( "t_pavement" ) );
    here.ter_set( far, ter_str_id( "t_pavement" ) );
    fp3d_snapshot::prepare_view( you, here );
    const fp3d_targeting::target road{ you.pos_abs(), here.get_abs( near ),
                                     fp3d_targeting::kind::terrain, "t_pavement" };
    const auto lines = fp3d_hud::inspect( you, here, road );
    REQUIRE( lines.size() >= 6 );
    CHECK_FALSE( lines.front().text.empty() );
    const auto has_text = []( const auto &details, const std::string &text ) {
        return std::any_of( details.begin(), details.end(), [&]( const auto &line ) {
            return line.text == text;
        } );
    };
    CHECK( has_text( lines, here.ter( near )->description.translated() ) );
    CHECK( has_text( lines, string_format( _( "Concealment: %d%%" ), here.coverage( near ) ) ) );
    CHECK( has_text( lines, string_format( _( "Move cost: %d" ), here.move_cost( near ) * 50 ) ) );
    CHECK( lines.back().text.find( _( "Lighting: " ) ) == 0 );

    const item rock( itype_id( "rock" ) );
    here.add_item_or_charges( near, rock );
    const fp3d_targeting::target object{ you.pos_abs(), here.get_abs( near ),
                                        fp3d_targeting::kind::item, "rock" };
    CHECK( has_text( fp3d_hud::inspect( you, here, object ), rock.tname() ) );
    here.furn_set( near, furn_str_id( "f_crate_c" ) );
    fp3d_snapshot::prepare_view( you, here );
    CHECK_FALSE( has_text( fp3d_hud::inspect( you, here, object ), rock.tname() ) );

    here.furn_set( near, furn_str_id( "f_null" ) );
    here.ter_set( near, ter_str_id( "t_wall" ) );
    fp3d_snapshot::prepare_view( you, here );
    const fp3d_targeting::target hidden{ you.pos_abs(), here.get_abs( far ),
                                        fp3d_targeting::kind::terrain, "t_pavement" };
    CHECK( fp3d_hud::inspect( you, here, hidden ).empty() );
    you.setpos( here, you.pos_bub( here ) + tripoint_rel_ms::east );
    CHECK( fp3d_hud::inspect( you, here, road ).empty() );
}

TEST_CASE( "fp3d_hud_describes_the_visible_creature_under_the_pointer", "[fp3d][hud]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto near = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( near, ter_str_id( "t_floor" ) );
    monster &zed = spawn_test_monster( "mon_zombie", near );
    here.build_map_cache( 0 );
    here.update_visibility_cache( 0 );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( you.sees( here, zed ) );

    const fp3d_targeting::target creature{ you.pos_abs(), here.get_abs( near ),
                                          fp3d_targeting::kind::creature, "mon_zombie" };
    const auto lines = fp3d_hud::inspect( you, here, creature );
    REQUIRE( !lines.empty() );
    const auto index_of = [&]( const std::string &text ) {
        const auto found = std::find_if( lines.begin(), lines.end(), [&]( const auto & line ) {
            return line.text == text;
        } );
        return found == lines.end() ? -1 : static_cast<int>( found - lines.begin() );
    };
    // The creature is the primary subject: its native name, wound bar and
    // attitude come before any terrain or furniture description.
    const int name = index_of( zed.disp_name() );
    REQUIRE( name >= 0 );
    CHECK( name <= 2 );
    nc_color bar_color = c_white;
    std::string bar_text;
    zed.get_HP_Bar( bar_color, bar_text );
    CHECK( index_of( bar_text ) > name );
    CHECK( index_of( zed.get_attitude().first ) > name );
    CHECK( index_of( uppercase_first_letter( here.tername( near ) ) ) > name );
}

TEST_CASE( "fp3d_reticle_on_a_monster_describes_that_monster", "[fp3d][hud][integration]" )
{
    // At 80% the horizontal ray passes above the sprite. Sweep the
    // full-height target with the native-size presentation setting.
    override_option full_height( "FP3D_MONSTER_SCALE", "100" );
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( p, ter_str_id( "t_pavement" ) );
    monster &zed = spawn_test_monster( "mon_zombie", p );
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( std::any_of( scene.sprites.begin(), scene.sprites.end(),
    []( const auto & image ) {
        return image.kind == fp3d_snapshot::sprite_kind::monster;
    } ) );
    // Same chain the 3D HUD uses: snapshot ray -> inspect -> panel lines.
    for( const int pitch : { 0, 10, 20, 30, 45 } ) {
        CAPTURE( pitch );
        const auto target = fp3d_targeting::ray( scene, 0, pitch );
        REQUIRE( target );
        INFO( "type=" << static_cast<int>( target->type ) << " id=" << target->id );
        const auto lines = fp3d_hud::inspect( you, here, *target );
        REQUIRE( !lines.empty() );
        const bool named = std::any_of( lines.begin(), lines.end(), [&]( const auto & line ) {
            return line.text == zed.disp_name();
        } );
        CHECK( named );
    }
    override_option compact( "FP3D_MONSTER_SCALE", "80" );
    const auto smaller = fp3d_snapshot::capture( you, here );
    const auto above = fp3d_targeting::ray( smaller, 0, 0 );
    CHECK_FALSE( ( above && above->id == "mon_zombie" ) );
    const auto center = fp3d_targeting::ray( smaller, 0, 30 );
    REQUIRE( center );
    CHECK( center->id == "mon_zombie" );
}

TEST_CASE( "fp3d_hud_names_the_monster_even_when_the_pick_landed_on_its_tile",
           "[fp3d][hud][integration]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::north;
    here.ter_set( p, ter_str_id( "t_pavement" ) );
    monster &zed = spawn_test_monster( "mon_zombie", p );
    fp3d_snapshot::prepare_view( you, here );
    // The pointer may resolve the tile instead of the actor (steep angle, low
    // furniture behind, stale ray). The visible actor standing there must still
    // be described first - this is the reported regression.
    const fp3d_targeting::target tile{ you.pos_abs(), here.get_abs( p ),
                                       fp3d_targeting::kind::terrain,
                                       here.ter( p ).id().str() };
    const auto lines = fp3d_hud::inspect( you, here, tile );
    REQUIRE( !lines.empty() );
    REQUIRE( lines.size() >= 2 );
    CHECK( lines[1].text == zed.disp_name() );
}

TEST_CASE( "fp3d_hud_body_health_keeps_limbs_independent_and_native_colors", "[fp3d][hud]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    you.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    const std::array<bodypart_id, 6> parts = { body_part_head, body_part_torso,
                                             body_part_arm_l, body_part_arm_r, body_part_leg_l, body_part_leg_r };
    const std::array<int, 6> hp = { 100, 87, 62, 37, 12, 0 };
    const std::array<nc_color, 6> colors = { c_green, c_light_green, c_yellow, c_light_red, c_red, c_red };
    for( size_t i = 0; i < parts.size(); ++i ) {
        you.set_part_hp_max( parts[i], 100 );
        you.set_part_hp_cur( parts[i], hp[i] );
    }
    const auto before_turn = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto before_rng = rng_get_engine();
    const auto hud = fp3d_hud::capture( you );
    REQUIRE( hud.body_regions.size() == parts.size() );
    for( size_t i = 0; i < parts.size(); ++i ) {
        CAPTURE( i );
        const auto &region = hud.body_regions[i];
        CHECK( region.label == body_part_name( parts[i] ) );
        CHECK( region.current == hp[i] );
        CHECK( region.maximum == 100 );
        CHECK( region.color == colors[i] );
        CHECK( region.color == display::get_bodygraph_bp_color( you, parts[i], bodygraph_var::hp ) );
        CHECK( you.get_part_hp_cur( parts[i] ) == hp[i] );
    }
    CHECK( calendar::turn == before_turn );
    CHECK( you.get_moves() == before_moves );
    CHECK( rng_get_engine() == before_rng );

    // Healing one leg must neither change nor mask the other leg's damage.
    you.set_part_hp_cur( body_part_leg_r, 100 );
    const auto healed = fp3d_hud::capture( you );
    REQUIRE( healed.body_regions.size() == parts.size() );
    CHECK( healed.body_regions[4].current == 12 );
    CHECK( healed.body_regions[4].color == c_red );
    CHECK( healed.body_regions[5].current == 100 );
    CHECK( healed.body_regions[5].color == c_green );

    // Native bodygraph threshold boundaries at exactly 12.5/37.5/62.5/87.5 percent.
    you.set_part_hp_max( body_part_head, 80 );
    const std::array<int, 4> boundaries = { 10, 30, 50, 70 };
    const std::array<nc_color, 4> boundary_colors = { c_light_red, c_yellow, c_light_green, c_green };
    for( size_t i = 0; i < boundaries.size(); ++i ) {
        CAPTURE( i );
        you.set_part_hp_cur( body_part_head, boundaries[i] );
        const auto boundary = fp3d_hud::capture( you );
        REQUIRE_FALSE( boundary.body_regions.empty() );
        CHECK( boundary.body_regions.front().color == boundary_colors[i] );
    }
}
TEST_CASE( "fp3d_displays_follow_native_character_information", "[fp3d][hud]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    restore_on_out_of_scope restore_debug( debug_mode );
    debug_mode = false;
    you.set_part_hp_max( body_part_arm_l, 100 );
    you.set_part_hp_cur( body_part_arm_l, 37 );
    you.set_pain( 35 );
    REQUIRE_FALSE( you.has_watch() );
    const auto ordinary = fp3d_hud::capture( you );
    CHECK( ordinary.temperature == "-" );
    CHECK( ordinary.day_time.find( to_string_time_of_day( calendar::turn ) ) == std::string::npos );
    CHECK( ordinary.status.find( std::to_string( you.get_stamina_max() ) ) == std::string::npos );
    CHECK( fp3d_hud::health_text( you, body_part_arm_l ).find( "37" ) == std::string::npos );
    CHECK( fp3d_hud::health_text( you, body_part_arm_l ).find( get_hp_bar( 37, 100 ).first ) == 0 );
    CHECK( ordinary.expanded.back().find( '/' ) == std::string::npos );
    CHECK( fp3d_entry::capture( you ).date.find( to_string_time_of_day( calendar::turn ) ) == std::string::npos );
    REQUIRE( you.wear_item( item( itype_id( "diving_watch" ) ), false ) );
    REQUIRE( you.has_watch() );
    const auto equipped = fp3d_hud::capture( you );
    CHECK( equipped.day_time.find( to_string_time_of_day( calendar::turn ) ) != std::string::npos );
    CHECK( equipped.temperature == display::get_temp( you ) );
    CHECK( equipped.temperature != "-" );
    CHECK( fp3d_entry::capture( you ).rows[3].second.find( equipped.temperature ) != std::string::npos );
    you.add_effect( efftype_id( "got_checked" ), 1_hours );
    const auto checked = fp3d_hud::capture( you );
    const auto pain = std::find_if( checked.status_entries.begin(), checked.status_entries.end(),
    []( const auto &entry ) { return entry.label == fp3d_ui::text( "Pain", "疼痛" ); } );
    REQUIRE( pain != checked.status_entries.end() );
    CHECK( pain->value == display::pain_text_color( you ).first );
    CHECK( pain->value.find( "35" ) != std::string::npos );
    debug_mode = true;
    CHECK( fp3d_hud::health_text( you, body_part_arm_l ) == "37/100" );
    you.toggle_trait( trait_id( "NOPAIN" ) );
    CHECK( fp3d_hud::health_text( you, body_part_arm_l ).find( "37" ) == std::string::npos );
}

TEST_CASE( "fp3d_reticle_reflects_current_aim_stability", "[fp3d][aim_reticle]" )
{
    using namespace fp3d_aim_reticle;
    CHECK( progress( 600, 200, 600 ) == 0.f );
    CHECK( progress( 400, 200, 600 ) == .5f );
    CHECK( progress( 200, 200, 600 ) == 1.f );
    CHECK( progress( 50, 200, 600 ) == 1.f );
    CHECK( progress( 700, 200, 600 ) == 0.f );
    CHECK( progress( 600, 650, 600 ) == 0.f );
    CHECK( radius( 900, 0 ) > radius( 900, .5f ) );
    CHECK( radius( 900, .5f ) > radius( 900, 1 ) );
    CHECK( radius( 900, 1 ) > 0.f );
    CHECK( color( 0, true )[0] > color( 0, true )[1] );
    CHECK( color( .5f, true )[1] > color( 0, true )[1] );
    CHECK( color( 1, true )[1] > color( 1, true )[0] );
    CHECK( color( 1, false ) == color( 0, false ) );
    const auto shape = corners( 20 );
    CHECK( shape[0][2].y == -20.f );
    CHECK( shape[1][2].x == 20.f );
    CHECK( shape[2][2].y == 20.f );
    CHECK( shape[3][2].x == -20.f );
    CHECK( shape[0].back().x < shape[1].front().x );
}

TEST_CASE( "spell_footprint_colors_and_clipping_follow_the_map_view", "[mp_spell][spell_overlay]" )
{
    const auto corner = fp3d_realtime_range::point_at( 5, 16, 128, true );
    CHECK( std::abs( corner.x - 5.f ) < .001f );
    CHECK( std::abs( corner.y - 5.f ) < .001f );
    const auto arc = fp3d_realtime_range::point_at( 5, 16, 128 );
    CHECK( arc.x < 4.f );
    CHECK( arc.y < 4.f );
    SDL_Surface *surface = SDL_CreateSurface( 80, 64, SDL_PIXELFORMAT_RGBA32 );
    REQUIRE( surface );
    on_out_of_scope release_surface( [=]() { SDL_DestroySurface( surface ); } );
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer( surface );
    REQUIRE( renderer );
    on_out_of_scope release_renderer( [=]() { SDL_DestroyRenderer( renderer ); } );
    auto &preview = fp3d_spell_mode::overlay;
    restore_on_out_of_scope restore( preview );
    const SDL_Rect view{ 20, 8, 48, 48 };
    const SDL_Rect clip{ 2, 2, 70, 58 };
    REQUIRE( SDL_SetRenderClipRect( renderer, &clip ) );
    const auto render = [&]( int z ) {
        REQUIRE( SDL_SetRenderDrawColor( renderer, 0, 0, 0, 255 ) );
        REQUIRE( SDL_RenderClear( renderer ) );
        fp3d_realtime_range::draw_spell( renderer, view, z, &*preview,
        []( const tripoint_abs_ms &p, float dx, float dy ) {
            return std::optional<SDL_FPoint>( SDL_FPoint{ p.x() + dx * 16.f, p.y() + dy * 16.f } );
        } );
        REQUIRE( SDL_FlushRenderer( renderer ) );
        SDL_Rect current{};
        REQUIRE( SDL_GetRenderClipRect( renderer, &current ) );
        CHECK( SDL_RectsEqual( &current, &clip ) );
    };
    const auto pixel = [&]( int x, int y ) {
        SDL_Color color{};
        REQUIRE( SDL_ReadSurfacePixel( surface, x, y, &color.r, &color.g, &color.b, &color.a ) );
        return color;
    };
    preview = fp3d_spell_mode::preview{ tripoint_abs_ms( 23, 30, 0 ), true, false,
                                       { tripoint_abs_ms( 50, 30, 0 ) } };
    render( 0 );
    CHECK( pixel( 50, 30 ).b > pixel( 50, 30 ).r );
    CHECK( pixel( 32, 30 ).g > pixel( 32, 30 ).r );
    CHECK( pixel( 14, 30 ).g == 0 );
    CHECK( pixel( 55, 30 ).b > pixel( 55, 30 ).r );
    preview->variable = true;
    render( 0 );
    CHECK( pixel( 55, 30 ).r > pixel( 55, 30 ).b );
    preview->valid = false;
    preview->area.clear();
    render( 0 );
    CHECK( pixel( 32, 30 ).r > pixel( 32, 30 ).g );
    CHECK( pixel( 50, 30 ).b == 0 );
    render( 1 );
    CHECK( pixel( 32, 30 ).r == 0 );
}

TEST_CASE( "fp3d_reticle_renders_four_inward_moving_colored_corners", "[fp3d][aim_reticle]" )
{
    SDL_Surface *surface = SDL_CreateSurface( 400, 360, SDL_PIXELFORMAT_RGBA32 );
    REQUIRE( surface );
    on_out_of_scope release_surface( [=]() { SDL_DestroySurface( surface ); } );
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer( surface );
    REQUIRE( renderer );
    on_out_of_scope release_renderer( [=]() { SDL_DestroyRenderer( renderer ); } );
    // Nonzero offset ensures the reticle follows the game viewport, not the window.
    constexpr SDL_FRect view{ 20, 12, 320, 280 };
    constexpr int x = 180;
    constexpr int y = 152;
    int previous = 100;
    for( const auto aim : { std::optional<float>( 0.f ), std::optional<float>( .5f ),
                            std::optional<float>( 1.f ), std::optional<float>() } ) {
        CAPTURE( aim.has_value(), aim.value_or( -1.f ) );
        REQUIRE( SDL_SetRenderDrawColor( renderer, 31, 46, 60, 255 ) );
        REQUIRE( SDL_RenderClear( renderer ) );
        REQUIRE( fp3d_aim_reticle::draw( renderer, view, aim ) );
        REQUIRE( SDL_RenderPresent( renderer ) );
        const auto tint = fp3d_aim_reticle::color( aim.value_or( 0.f ), aim.has_value() );
        const auto pixel_matches = [&]( int px, int py, const fp3d_aim_reticle::rgb &expected ) {
            Uint8 r, g, b;
            return SDL_ReadSurfacePixel( surface, px, py, &r, &g, &b, nullptr ) &&
                   expected == fp3d_aim_reticle::rgb{ r, g, b };
        };
        int top = 0;
        int right = 0;
        int bottom = 0;
        int left = 0;
        for( int step = 5; step < 40; ++step ) {
            if( pixel_matches( x, y - step, tint ) ) {
                top = step;
            }
            if( pixel_matches( x + step, y, tint ) ) {
                right = step;
            }
            if( pixel_matches( x, y + step, tint ) ) {
                bottom = step;
            }
            if( pixel_matches( x - step, y, tint ) ) {
                left = step;
            }
        }
        CAPTURE( top, right, bottom, left );
        CHECK( top > 5 );
        CHECK( std::abs( top - bottom ) <= 2 );
        CHECK( std::abs( top - right ) <= 2 );
        CHECK( std::abs( top - left ) <= 2 );
        CHECK( pixel_matches( x, y, { 242, 242, 242 } ) );
        CHECK( pixel_matches( x + top / 2, y + top / 2, { 31, 46, 60 } ) );
        if( aim ) {
            CHECK( top < previous );
            previous = top;
        } else {
            CHECK( top > previous );
        }
    }
}
#endif

#if defined(TILES) && defined(ENABLE_FP3D)
#include "weapon_mode.h"
#include "weapon_mode_wheel_layout.h"
#include "character_martial_arts.h"
#include "fp3d_peer_inventory.h"
#include "martialarts.h"
#include "monster.h"
#include "item_location.h"

TEST_CASE( "weapon_mode_pages_keep_normal_and_cover_every_slot", "[fp3d][weapon_mode]" )
{
    for( int total = 2; total <= 32; ++total ) {
        weapon_mode::wheel_pages pages{ total };
        int next = 1;
        for( int p = 0; p < pages.count(); ++p ) {
            REQUIRE( pages.page == p );
            REQUIRE( pages.index( 0 ) == 0 );
            REQUIRE( pages.slots() <= 4 );
            REQUIRE( pages.index( pages.slots() ) == -1 );
            for( int slot = 1; slot < pages.slots(); ++slot ) {
                REQUIRE( pages.index( slot ) == next );
                weapon_mode::wheel_pages reopened{ total };
                reopened.open( next );
                REQUIRE( reopened.page == p );
                REQUIRE( reopened.preview( next ) == next );
                ++next;
            }
            pages.turn( 1 );
        }
        CHECK( next == total );
        CHECK( pages.page == 0 );
        pages.turn( -1 );
        CHECK( pages.page == pages.count() - 1 );
    }
}

TEST_CASE( "weapon_mode_second_page_boxing_local_host_and_guest", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    on_out_of_scope reset( []() {
        clear_avatar();
    } );
    avatar &host = get_avatar();
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 88725 ) );
    guest.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    fp3d_multiplayer::inventory_session server;
    for( avatar *who : { &host, &guest } ) {
        who->martial_arts_data->set_style( matype_id( "style_boxing" ), true );
        who->set_skill_level( skill_id( "unarmed" ), 5 );
        const auto choices = weapon_mode::options( *who, true );
        REQUIRE( choices.size() == 5 );
        weapon_mode::wheel_pages pages{ static_cast<int>( choices.size() ) };
        REQUIRE( pages.count() == 2 );
        REQUIRE( pages.hit( 0, 0, 200 ) == weapon_mode::wheel_pages::center_button );
        CHECK( pages.hit( 130, 0, 200 ) == 1 );
        CHECK( pages.hit( 0, 130, 200 ) == 2 );
        CHECK( pages.hit( -130, 0, 200 ) == 3 );
        pages.turn( 1 );
        CHECK( pages.hit( 0, -130, 200 ) == 0 );
        CHECK( pages.hit( 0, 300, 200 ) == -1 );
        const int index = pages.hit( 0, 130, 200 );
        REQUIRE( index == 4 );
        const auto &counter = choices[index];
        REQUIRE( counter.id == "tec_boxing_counter" );
        REQUIRE( counter.locked );
        CHECK_FALSE( weapon_mode::select( *who, "", counter.id ) );
        if( who == &host ) {
            const auto classic = weapon_mode::options( *who, false );
            REQUIRE( classic.size() == choices.size() );
            CHECK( classic[index].id == counter.id );
            CHECK( classic[index].locked );
        }
        who->martial_arts_data->ma_ondodge_effects( *who );
        const auto ready = weapon_mode::options( *who, true );
        REQUIRE( ready.size() == choices.size() );
        REQUIRE( ready[index].id == counter.id );
        CHECK_FALSE( ready[index].locked );
        if( who == &host ) {
            REQUIRE( weapon_mode::select( host, "", counter.id ) );
            CHECK( weapon_mode::selected( guest ).empty() );
        } else {
            server.handle( guest, get_map(), "mode::" + counter.id );
        }
        CHECK( fp3d_hud::capture_peer( *who ).weapon_mode == counter.id );
    }
    server.handle( guest, get_map(), "mode::" );
    CHECK( weapon_mode::selected( guest ).empty() );
    CHECK( weapon_mode::selected( host ) == "tec_boxing_counter" );
}

TEST_CASE( "weapon_mode_styles_validate_local_and_guest_choices", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    avatar &who = get_avatar();
    auto &ma = *who.martial_arts_data;
    on_out_of_scope reset( [&]() {
        weapon_mode::clear_guards();
        clear_avatar();
    } );
    fp3d_multiplayer::inventory_session server;
    const auto offered = [&]( const std::string &id, bool passive = false ) {
        for( bool realtime : { false, true } ) {
            const auto choices = weapon_mode::options( who, realtime );
            if( std::none_of( choices.begin(), choices.end(), [&]( const auto &o ) {
                return o.id == id && o.passive == passive && !o.locked;
            } ) ) {
                return false;
            }
        }
        return true;
    };
    ma.set_style( matype_id( "style_boxing" ), true );
    who.set_skill_level( skill_id( "unarmed" ), 0 );
    CHECK( offered( "tec_boxing_cross" ) );
    CHECK_FALSE( offered( "tec_boxing_upper" ) );
    CHECK_FALSE( weapon_mode::select( who, "", "tec_boxing_upper" ) );
    who.set_skill_level( skill_id( "unarmed" ), 6 );
    CHECK( offered( "tec_boxing_upper" ) );
    CHECK_FALSE( offered( "tec_boxing_counter" ) );
    ma.ma_ondodge_effects( who );
    CHECK( offered( "tec_boxing_counter" ) );
    ma.clear_all_effects( who );
    CHECK_FALSE( offered( "tec_boxing_counter" ) );
    server.handle( who, get_map(), "mode::tec_boxing_upper" );
    CHECK( fp3d_hud::capture_peer( who ).weapon_mode == "tec_boxing_upper" );
    ma.set_style( matype_id( "style_brawling" ), true );
    CHECK( weapon_mode::selected( who ).empty() );
    CHECK( offered( "tec_brawl_feint_unarmed", true ) );
    CHECK( offered( "tec_brawl_break_unarmed", true ) );
    CHECK_FALSE( weapon_mode::select( who, "", "tec_brawl_break_unarmed" ) );
    REQUIRE( weapon_mode::select( who, "", "tec_brawl_trip" ) );
    server.handle( who, get_map(), "mode::tec_boxing_upper" );
    CHECK( weapon_mode::selected( who ) == "tec_brawl_trip" );
    who.set_wielded_item( item( itype_id( "i_staff" ) ) );
    CHECK( weapon_mode::selected( who ).empty() );
    CHECK_FALSE( offered( "tec_brawl_trip" ) );
    who.set_skill_level( skill_id( "melee" ), 6 );
    ma.set_style( matype_id( "style_bojutsu" ), true );
    CHECK( offered( "SWEEP" ) );
    CHECK( offered( "WBLOCK_2" ) );
    CHECK( offered( "tec_bojutsu_thrust" ) );
    CHECK( offered( "tec_bojutsu_frontstrike", true ) );
    CHECK( offered( "tec_bojutsu_kneestrike", true ) );
    server.handle( who, get_map(), "mode:i_staff:tec_bojutsu_thrust" );
    CHECK( weapon_mode::selected( who ) == "tec_bojutsu_thrust" );
    CHECK_FALSE( weapon_mode::select( who, "i_staff", "tec_bojutsu_frontstrike" ) );
    REQUIRE( weapon_mode::select( who, "i_staff", "WBLOCK_2" ) );
    weapon_mode::hold( who, true );
    CHECK( weapon_mode::guarding( who ) );
    weapon_mode::hold( who, false );
    who.set_wielded_item( item( itype_id( "fire_ax" ) ) );
    CHECK_FALSE( offered( "tec_bojutsu_thrust" ) );
    CHECK_FALSE( weapon_mode::select( who, "fire_ax", "tec_bojutsu_thrust" ) );
    CHECK_FALSE( offered( "SWEEP" ) );
    ma.reset_style();
    CHECK( offered( "SWEEP" ) );
}

TEST_CASE( "weapon_mode_guest_styles_are_independent_of_host", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    on_out_of_scope reset( []() {
        clear_avatar();
    } );
    avatar &host = get_avatar();
    host.set_wielded_item( item( itype_id( "fire_ax" ) ) );
    host.set_skill_level( skill_id( "melee" ), 4 );
    REQUIRE( weapon_mode::select( host, "fire_ax", "SWEEP" ) );
    avatar guest;
    guest.set_body();
    guest.normalize();
    guest.setID( character_id( 88724 ) );
    guest.setpos( get_map(), tripoint_bub_ms( 65, 65, 0 ) );
    guest.martial_arts_data->set_style( matype_id( "style_boxing" ), true );
    guest.set_skill_level( skill_id( "unarmed" ), 4 );
    fp3d_multiplayer::inventory_session server;
    server.handle( guest, get_map(), "mode::tec_boxing_upper" );
    CHECK( fp3d_hud::capture_peer( guest ).weapon_mode == "tec_boxing_upper" );
    const auto choices = weapon_mode::options( guest, true );
    CHECK( std::any_of( choices.begin(), choices.end(), []( const auto &o ) {
        return o.id == "tec_boxing_upper" && o.detail.find( "2" ) != std::string::npos;
    } ) );
    server.handle( guest, get_map(), "mode:fire_ax:SWEEP" );
    CHECK( weapon_mode::selected( guest ) == "tec_boxing_upper" );
    guest.martial_arts_data->reset_style();
    server.handle( guest, get_map(), "mode::tec_boxing_upper" );
    CHECK( fp3d_hud::capture_peer( guest ).weapon_mode.empty() );
    CHECK( weapon_mode::options( guest, true ).empty() );
    CHECK( weapon_mode::selected( host ) == "SWEEP" );
}

TEST_CASE( "weapon_mode_guard_performs_native_staff_counter", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    clear_map();
    auto &tracker = get_creature_tracker();
    const bool old = tracker.continuous_projection();
    on_out_of_scope reset( [&]() {
        weapon_mode::clear_guards();
        tracker.set_continuous_projection( old );
        clear_map();
        clear_avatar();
    } );
    avatar &who = get_avatar();
    who.set_wielded_item( item( itype_id( "i_staff" ) ) );
    who.martial_arts_data->set_style( matype_id( "style_bojutsu" ), true );
    who.set_skill_level( skill_id( "melee" ), 6 );
    REQUIRE( weapon_mode::select( who, "i_staff", "WBLOCK_2" ) );
    for( bool realtime : { false, true } ) {
        tracker.set_continuous_projection( realtime );
        monster &source = spawn_test_monster( "mon_zombie", who.pos_bub() +
                                              ( realtime ? tripoint::west : tripoint::east ) );
        who.blocks_left = 0;
        who.set_moves( 500 );
        who.set_stamina( who.get_stamina_max() );
        weapon_mode::hold( who, true );
        bodypart_id bp = bodypart_str_id( "torso" ).id();
        damage_instance hit( damage_type_id( "bash" ), 20 );
        REQUIRE( who.block_hit( &source, bp, hit ) );
        CHECK( hit.total_damage() < 20 );
        CHECK( who.get_moves() < 500 );
        weapon_mode::hold( who, false );
    }
}

TEST_CASE( "weapon_mode_style_unarmed_duration", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool old = tracker.continuous_projection();
    on_out_of_scope reset( [&]() {
        tracker.set_continuous_projection( old );
        clear_avatar();
    } );
    avatar &who = get_avatar();
    who.martial_arts_data->set_style( matype_id( "style_ninjutsu" ), true );
    who.set_skill_level( skill_id( "unarmed" ), 6 );
    REQUIRE( weapon_mode::select( who, "", "tec_ninjutsu_takedown" ) );
    const efftype_id down( "downed" );
    for( bool realtime : { false, true } ) {
        tracker.set_continuous_projection( realtime );
        monster zed( mtype_id( "mon_zombie" ) );
        damage_instance damage( damage_type_id( "bash" ), 12 );
        int cost = 150;
        auto empty = who.get_wielded_item();
        who.perform_technique( matec_id( weapon_mode::selected( who ) ).obj(), zed, damage, cost, empty );
        REQUIRE( zed.has_effect( down ) );
        CHECK( weapon_mode::timed( zed, "downed" ) == realtime );
        if( realtime ) {
            CHECK( zed.get_effect_dur( down ) == 4_turns );
            weapon_mode::advance( zed, std::chrono::milliseconds( 3999 ) );
            CHECK( zed.has_effect( down ) );
            weapon_mode::advance( zed, std::chrono::milliseconds( 1 ) );
            CHECK_FALSE( zed.has_effect( down ) );
        } else {
            CHECK( zed.get_effect_dur( down ) >= 1_turns );
            CHECK( zed.get_effect_dur( down ) <= 2_turns );
        }
    }
}

TEST_CASE( "weapon_mode_held_guard_blocks_repeatedly_and_releases", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    auto &who = get_avatar();
    auto &tracker = get_creature_tracker();
    const bool old = tracker.continuous_projection();
    on_out_of_scope reset( [&]() {
        weapon_mode::clear_guards();
        tracker.set_continuous_projection( old );
        clear_avatar();
    } );
    monster source( mtype_id( "mon_zombie" ) );
    who.set_skill_level( skill_id( "melee" ), 0 );
    fp3d_multiplayer::inventory_session server;
    for( bool realtime : { false, true } ) {
        tracker.set_continuous_projection( realtime );
        for( const auto &entry : std::vector<std::pair<std::string, std::string>>{
                 { "fire_ax", "WBLOCK_1" }, { "cudgel", "WBLOCK_2" }, { "testflames", "WBLOCK_3" } } ) {
            CAPTURE( entry.first, realtime );
            who.set_wielded_item( item( itype_id( entry.first ) ) );
            server.handle( who, get_map(), "mode:" + entry.first + ":" + entry.second );
            REQUIRE( weapon_mode::defense_selected( who ) );
            who.blocks_left = 0;
            REQUIRE_FALSE( weapon_mode::guarding( who ) );
            weapon_mode::hold( who, true );
            REQUIRE( weapon_mode::guarding( who ) );
            for( int i = 0; i < 3; ++i ) {
                bodypart_id bp = bodypart_str_id( "torso" ).id();
                damage_instance hit( damage_type_id( "bash" ), 20 );
                CHECK( who.block_hit( &source, bp, hit ) );
                CHECK( hit.total_damage() < 20 );
                CHECK( who.blocks_left == 0 );
            }
            weapon_mode::hold( who, false );
            CHECK_FALSE( weapon_mode::guarding( who ) );
            bodypart_id bp = bodypart_str_id( "torso" ).id();
            damage_instance hit( damage_type_id( "bash" ), 20 );
            CHECK_FALSE( who.block_hit( &source, bp, hit ) );
            CHECK( hit.total_damage() == 20 );
            weapon_mode::hold( who, true );
            REQUIRE( weapon_mode::select( who, entry.first, "" ) );
            CHECK_FALSE( weapon_mode::guarding( who ) );
            weapon_mode::hold( who, true );
            CHECK_FALSE( weapon_mode::guarding( who ) );
        }
    }
}

TEST_CASE( "weapon_mode_inventory_and_authority", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    avatar &who = get_avatar();
    who.set_wielded_item( item( itype_id( "fire_ax" ) ) );
    const auto held = who.get_wielded_item();
    REQUIRE( held );
    who.set_skill_level( skill_id( "melee" ), 0 );
    CHECK_FALSE( weapon_mode::select( who, "fire_ax", "SWEEP" ) );
    who.set_skill_level( skill_id( "melee" ), 3 );
    const int before = who.get_moves();
    fp3d_multiplayer::inventory_session server;
    server.handle( who, get_map(), "mode:fire_ax:SWEEP" );
    CHECK( weapon_mode::selected( who, *held ) == "SWEEP" );
    CHECK( fp3d_hud::capture_peer( who ).weapon_mode == "SWEEP" );
    for( const char *payload : { "mode:bat:BRUTAL", "mode:fire_ax:WBLOCK_2", "mode:fire_ax:RAPID",
                                 "mode:fire_ax:bogus", "mode:fire_ax:BRUTAL:SWEEP" } ) {
        server.handle( who, get_map(), payload );
        CHECK( weapon_mode::selected( who, *held ) == "SWEEP" );
    }
    server.handle( who, get_map(), "mode:fire_ax:" );
    CHECK( weapon_mode::selected( who, *held ).empty() );
    CHECK( who.get_moves() == before );
    REQUIRE( weapon_mode::select( who, "fire_ax", "BRUTAL" ) );
    who.set_wielded_item( item( itype_id( "bat" ) ) );
    CHECK( weapon_mode::selected( who, *who.get_wielded_item() ).empty() );
    CHECK_FALSE( weapon_mode::select( who, "fire_ax", "SWEEP" ) );
    clear_avatar();
}

TEST_CASE( "weapon_mode_wheel_filters_and_units", "[fp3d][weapon_mode]" )
{
    CHECK( weapon_mode::options( "rock", false ).empty() );
    for( bool realtime : { false, true } ) {
        const auto axe = weapon_mode::options( "fire_ax", realtime );
        REQUIRE( axe.size() == 4 );
        CHECK( axe.front().id.empty() );
        for( const auto &entry : axe ) {
            CHECK_FALSE( entry.passive );
            if( entry.id == "SWEEP" ) {
                CHECK( entry.detail.find( realtime ? "4 " : "1–2 " ) != std::string::npos );
            }
            if( entry.id == "BRUTAL" ) {
                CHECK( entry.detail.find( realtime ? "2 " : "1 " ) != std::string::npos );
            }
        }
        const auto wood = weapon_mode::options( "sword_wood", realtime );
        REQUIRE( wood.size() == 2 );
        CHECK_FALSE( wood.back().passive );
        CHECK( weapon_mode::defensive( wood.back().id ) );
    }
}

TEST_CASE( "weapon_mode_fire_axe_respects_native_requirements", "[fp3d][weapon_mode]" )
{
    clear_map();
    clear_avatar();
    avatar &who = get_avatar();
    who.set_wielded_item( item( itype_id( "fire_ax" ) ) );
    const auto held = who.get_wielded_item();
    monster &zed = spawn_test_monster( "mon_zombie", who.pos_bub() + tripoint::east );
    const matec_id sweep( "SWEEP" );
    const matec_id brutal( "BRUTAL" );
    who.set_skill_level( skill_id( "melee" ), 0 );
    CHECK_FALSE( who.evaluate_technique( sweep, zed, held, false ) );
    who.set_skill_level( skill_id( "melee" ), 3 );
    CHECK( who.evaluate_technique( sweep, zed, held, false ).has_value() );
    CHECK_FALSE( who.evaluate_technique( sweep, zed, held, true ) );
    CHECK_FALSE( who.evaluate_technique( brutal, zed, held, false ) );
    CHECK( who.evaluate_technique( brutal, zed, held, true ).has_value() );
    clear_map();
    clear_avatar();
}

TEST_CASE( "weapon_mode_realtime_stun_and_disarm", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool old = tracker.continuous_projection();
    on_out_of_scope reset( [&]() {
        tracker.set_continuous_projection( old );
        clear_avatar();
    } );
    tracker.set_continuous_projection( true );
    avatar &who = get_avatar();
    who.set_skill_level( skill_id( "melee" ), 4 );
    const auto check = [&]( const char *weapon, const char *tech, const char *effect_name, int seconds ) {
        who.set_wielded_item( item( itype_id( weapon ) ) );
        auto held = who.get_wielded_item();
        REQUIRE( weapon_mode::select( who, weapon, tech ) );
        monster zed( mtype_id( "mon_zombie" ) );
        damage_instance damage( damage_type_id( "bash" ), 12 );
        int cost = 150;
        auto technique = matec_id( tech ).obj();
        technique.knockback_dist = 0;
        const efftype_id id( effect_name );
        who.perform_technique( technique, zed, damage, cost, held );
        REQUIRE( zed.get_effect_dur( id ) == time_duration::from_turns( seconds ) );
        weapon_mode::advance( zed, std::chrono::milliseconds( seconds * 1000 - 50 ) );
        CHECK( zed.has_effect( id ) );
        weapon_mode::advance( zed, std::chrono::milliseconds( 50 ) );
        CHECK_FALSE( zed.has_effect( id ) );
    };
    check( "fire_ax", "BRUTAL", "stunned", 2 );
    check( "chain", "WRAP", "stunned", 4 );
    check( "art_trident", "DEF_DISARM", "disarmed", 800 );
}

TEST_CASE( "weapon_mode_sweep_uses_only_one_clock", "[fp3d][weapon_mode]" )
{
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool old = tracker.continuous_projection();
    on_out_of_scope reset( [&]() {
        tracker.set_continuous_projection( old );
        clear_avatar();
    } );
    avatar &who = get_avatar();
    who.set_wielded_item( item( itype_id( "fire_ax" ) ) );
    auto held = who.get_wielded_item();
    const efftype_id down( "downed" );
    for( bool realtime : { false, true } ) {
        tracker.set_continuous_projection( realtime );
        monster zed( mtype_id( "mon_zombie" ) );
        damage_instance damage( damage_type_id( "bash" ), 12 );
        int cost = 150;
        who.perform_technique( matec_id( "SWEEP" ).obj(), zed, damage, cost, held );
        REQUIRE( zed.has_effect( down ) );
        if( !realtime ) {
            CHECK( zed.get_effect_dur( down ) >= 1_turns );
            CHECK( zed.get_effect_dur( down ) <= 2_turns );
            CHECK_FALSE( weapon_mode::timed( zed, "downed" ) );
        } else {
            REQUIRE( zed.get_effect_dur( down ) == 4_turns );
            zed.Creature::process_effects();
            CHECK( zed.get_effect_dur( down ) == 4_turns );
            weapon_mode::advance( zed, std::chrono::milliseconds( 3950 ) );
            CHECK( zed.has_effect( down ) );
            weapon_mode::advance( zed, std::chrono::milliseconds( 50 ) );
            CHECK_FALSE( zed.has_effect( down ) );
            CHECK_FALSE( weapon_mode::timed( zed, "downed" ) );
        }
    }
}
#endif
