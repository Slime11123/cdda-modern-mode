#include "fp3d_inventory.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include "avatar.h"
#include "avatar_action.h"
#include "calendar.h"
#include "cata_catch.h"
#include "flag.h"
#include "item.h"
#include "itype.h"
#include "item_location.h"
#include "map.h"
#include "map_helpers.h"
#include "magic.h"
#include "relic.h"
#include "player_helpers.h"
#include "rng.h"
#include "scoped_rng.h"

TEST_CASE( "fp3d_fault_mending_requires_a_live_repairable_target", "[fp3d][inventory]" )
{
    using namespace fp3d_inventory;
    clear_avatar();
    avatar &you = get_avatar();
    you.set_wielded_item( item( itype_id( "mp3" ) ) );
    auto target = you.get_wielded_item();
    const fault_id fault( "fault_electronic_blown_fuse" );
    REQUIRE( target->set_fault( fault, true, false ) );
    const auto offered = [&]( bool live ) {
        const auto options = use_options( target, you, get_map(), live );
        return std::any_of( options.begin(), options.end(), []( const use_option &opt ) {
            return opt.method == mend_from_inventory;
        } );
    };
    CHECK_FALSE( offered( false ) );
    CHECK( offered( true ) );
    operation request;
    request.kind = operation_kind::use;
    request.items.emplace_back( target, 1 );
    request.use_method = mend_from_inventory;
    CHECK( is_single_repair( request ) );
    CHECK( is_realtime_native_use( request ) );
    target->remove_fault( fault );
    CHECK_FALSE( offered( true ) );
    CHECK_FALSE( is_realtime_native_use( request ) );
}

TEST_CASE( "fp3d_item_use_preview_preserves_normal_samples_items_and_turn", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    for( const itype_id id : {
             itype_id( "atomic_lamp" ), itype_id( "mp3" ), itype_id( "bandages" ),
             itype_id( "aspirin" ), itype_id( "water" ), itype_id( "rock" )
         } ) {
        CAPTURE( id );
        you.set_wielded_item( item( id ) );
        const auto location = you.get_wielded_item();
        const auto charges = location->charges;
        const auto engine = rng_get_engine();
        const auto clock = calendar::turn;
        const int moves = you.get_moves();
        double expected;
        {
            scoped_rng_restore preserve;
            expected = normal_roll( 12, 3 );
        }
        fp3d_inventory::use_options( location, you, here );
        CHECK( rng_get_engine() == engine );
        CHECK( normal_roll( 12, 3 ) == expected );
        REQUIRE( location );
        CHECK( location->typeId() == id );
        CHECK( location->charges == charges );
        CHECK( you.get_moves() == moves );
        CHECK( calendar::turn == clock );
        CHECK_FALSE( you.activity );
    }
}

TEST_CASE( "fp3d_live_deployment_only_accepts_one_matching_item", "[fp3d][inventory][realtime_native]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    fp3d_inventory::operation request;
    request.kind = fp3d_inventory::operation_kind::use;
    SECTION( "furniture" ) {
        you.set_wielded_item( item( itype_id( "432gal_drum_rubber" ) ) );
        request.use_method = "deploy_furn";
    }
    SECTION( "appliance" ) {
        you.set_wielded_item( item( itype_id( "apartment_fridge" ) ) );
        request.use_method = "deploy_appliance";
    }
    SECTION( "tent" ) {
        you.set_wielded_item( item( itype_id( "tent_kit" ) ) );
        request.use_method = "deploy_tent";
    }
    CHECK_FALSE( fp3d_inventory::is_deployment( request ) );
    request.items.emplace_back( you.get_wielded_item(), 1 );
    REQUIRE( fp3d_inventory::is_deployment( request ) );
    request.activate_relic = true;
    CHECK_FALSE( fp3d_inventory::is_deployment( request ) );
    request.activate_relic = false;
    request.items.front().second = 2;
    CHECK_FALSE( fp3d_inventory::is_deployment( request ) );
    request.items.front().second = 1;
    request.use_method = request.use_method == "deploy_furn" ? "deploy_appliance" : "deploy_furn";
    CHECK_FALSE( fp3d_inventory::is_deployment( request ) );
    request.items.clear();
    request.items.emplace_back( item_location(), 1 );
    CHECK_FALSE( fp3d_inventory::is_deployment( request ) );
}

TEST_CASE( "fp3d_realtime_topical_medication_requires_a_body_part", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    you.set_wielded_item( item( itype_id( "bfipowder" ) ) );
    const auto location = you.get_wielded_item();
    REQUIRE( location );
    const auto classic = fp3d_inventory::use_options( location, you, here );
    REQUIRE( classic.size() == 1 );
    CHECK( classic.front().method.empty() );
    const auto live = fp3d_inventory::use_options( location, you, here, true );
    REQUIRE( live.size() == 1 );
    CHECK( live.front().method == "heal" );
    CHECK( live.front().enabled );
    CHECK_FALSE( you.activity );
}

TEST_CASE( "fp3d_item_use_choices_preserve_native_effects_and_costs", "[fp3d][inventory]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    you.set_wielded_item( item( itype_id( "atomic_lamp" ) ) );
    you.set_moves( 1000 );
    auto loc = you.get_wielded_item();
    const auto engine = rng_get_engine();
    const auto clock = calendar::turn;
    const auto options = fp3d_inventory::use_options( loc, you, here );
    REQUIRE( options.size() == 1 );
    REQUIRE( options.front().enabled );
    CHECK_FALSE( options.front().name.empty() );
    CHECK( rng_get_engine() == engine );
    CHECK( you.get_moves() == 1000 );
    CHECK( calendar::turn == clock );
    avatar_action::use_item( you, loc, options.front().method );
    REQUIRE( loc );
    REQUIRE( loc->typeId() == itype_id( "atomic_lamp_off" ) );
    const int native_moves = you.get_moves();
    you.set_wielded_item( item( itype_id( "atomic_lamp" ) ) );
    you.set_moves( 1000 );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::use;
    action.items.emplace_back( you.get_wielded_item(), 1 );
    action.use_method = "invalid_method";
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == 1000 );
    action.use_method = options.front().method;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_wielded_item()->typeId() == itype_id( "atomic_lamp_off" ) );
    CHECK( you.get_moves() == native_moves );
    CHECK( calendar::turn == clock );
    you.set_wielded_item( item( itype_id( "mp3" ) ) );
    const auto empty_mp3 = fp3d_inventory::use_options( you.get_wielded_item(), you, here );
    const auto music = std::find_if( empty_mp3.begin(), empty_mp3.end(), []( const auto & option ) {
        return option.method == "MP3";
    } );
    REQUIRE( music != empty_mp3.end() );
    CHECK_FALSE( music->enabled );
}

TEST_CASE( "fp3d_relic_use_matches_native_history_charges_and_effect", "[fp3d][inventory]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    relic artifact;
    artifact.add_active_effect( fake_spell( spell_id( "test_spell_montage" ), true ) );
    relic_charge_info charge;
    charge.charges = 2;
    charge.max_charges = 2;
    charge.charges_per_use = 1;
    artifact.overwrite_charge( charge );
    item object( itype_id( "rock" ) );
    object.overwrite_relic( artifact );
    SECTION( "obtain and use" ) {}
    SECTION( "use in place" ) {
        object.set_flag( flag_id( "ALLOWS_REMOTE_USE" ) );
    }
    you.set_wielded_item( object );
    you.set_stamina( 5000 );
    you.set_moves( 1000 );
    you.last_item = itype_id::NULL_ID();
    const auto clock = calendar::turn;
    const auto engine = rng_get_engine();
    auto location = you.get_wielded_item();
    avatar_action::use_item( you, location );
    REQUIRE( location );
    REQUIRE( location->relic_data->charges() == 1 );
    REQUIRE( you.get_stamina() > 5000 );
    REQUIRE( you.last_item == object.typeId() );
    const auto native_engine = rng_get_engine();
    const int native_moves = you.get_moves();
    const int native_stamina = you.get_stamina();
    const auto native_last_item = you.last_item;
    you.set_wielded_item( object );
    you.set_stamina( 5000 );
    you.set_moves( 1000 );
    you.last_item = itype_id::NULL_ID();
    rng_get_engine() = engine;
    location = you.get_wielded_item();
    const auto options = fp3d_inventory::use_options( location, you, here );
    REQUIRE( options.size() == 1 );
    REQUIRE( options.front().relic );
    REQUIRE( options.front().enabled );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::use;
    action.items.emplace_back( location, 1 );
    action.activate_relic = true;
    REQUIRE( fp3d_inventory::execute( action, you, here ) );
    REQUIRE( location );
    CHECK( location->relic_data->charges() == 1 );
    CHECK( you.last_item == native_last_item );
    CHECK( you.get_moves() == native_moves );
    CHECK( you.get_stamina() == native_stamina );
    CHECK( calendar::turn == clock );
    CHECK( rng_get_engine() == native_engine );
}

TEST_CASE( "fp3d_relic_does_not_bypass_native_tool_without_use_action", "[fp3d][inventory]" )
{
    clear_avatar();
    avatar &you = get_avatar();
    map &here = get_map();
    relic artifact;
    artifact.add_active_effect( fake_spell( spell_id( "test_spell_montage" ), true ) );
    item object( itype_id( "anvil" ) );
    REQUIRE( object.is_tool() );
    REQUIRE_FALSE( object.type->has_use() );
    object.overwrite_relic( artifact );
    you.set_wielded_item( object );
    you.set_stamina( 5000 );
    you.set_moves( 1000 );
    const auto engine = rng_get_engine();
    const auto options = fp3d_inventory::use_options( you.get_wielded_item(), you, here );
    REQUIRE( options.size() == 1 );
    CHECK_FALSE( options.front().enabled );
    fp3d_inventory::operation action;
    action.kind = fp3d_inventory::operation_kind::use;
    action.items.emplace_back( you.get_wielded_item(), 1 );
    action.activate_relic = true;
    CHECK_FALSE( fp3d_inventory::execute( action, you, here ) );
    CHECK( you.get_moves() == 1000 );
    CHECK( you.get_stamina() == 5000 );
    CHECK( rng_get_engine() == engine );
    // Calling the explicit native bridge directly must preserve the same gate.
    auto location = you.get_wielded_item();
    avatar_action::use_item( you, location );
    REQUIRE( you.get_stamina() == 5000 );
    const auto native_last_item = you.last_item;
    you.last_item = itype_id::NULL_ID();
    avatar_action::use_item( you, location, {}, true );
    CHECK( you.get_stamina() == 5000 );
    CHECK( you.get_moves() == 1000 );
    CHECK( you.last_item == native_last_item );
    CHECK( rng_get_engine() == engine );
}
#endif
