#include "fp3d_hud.h"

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
    CHECK( live.status_entries.size() == 5 );
    tracker.set_continuous_projection( false );
    CHECK( fp3d_hud::capture( you ).nearby_sound.empty() );
}

TEST_CASE( "fp3d_status_hud_shows_five_live_meters", "[fp3d][status_meters]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    you.set_stamina( you.get_stamina_max() );
    you.set_pain( 0 );
    you.set_hunger( 0 );
    you.set_thirst( 0 );
    const auto full = fp3d_hud::capture( you );
    REQUIRE( full.status_entries.size() == 5 );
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
    REQUIRE( changed.status_entries.size() == 5 );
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
