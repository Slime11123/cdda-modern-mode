#include "fp3d_sky.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <cmath>

#include "cata_catch.h"
#include "avatar.h"
#include "fp3d_iris_frame.h"
#include "fp3d_snapshot.h"
#include "map.h"
#include "map_helpers.h"
#include "player_helpers.h"
#include "type_id.h"

TEST_CASE( "fp3d_iris_biome_preserves_regional_water_and_precipitation",
           "[fp3d][iris_biome][nogame]" )
{
    using landscape = fp3d_snapshot::landscape_climate;
    using fp3d_iris::biome_constant;
    using fp3d_iris::map_scene_biome;
    const auto check = []( landscape terrain, float temperature, float humidity,
    std::string_view id, std::string_view category, std::string_view precipitation ) {
        CAPTURE( id, temperature, humidity );
        const auto biome = map_scene_biome( { terrain, temperature, humidity } );
        CHECK( biome_constant( id ) == biome.id );
        CHECK( biome_constant( category ) == biome.category );
        CHECK( biome_constant( precipitation ) == biome.precipitation );
        CHECK( biome.rainfall == Approx( humidity / 100.f ) );
    };
    check( landscape::ocean, 26, 80, "BIOME_WARM_OCEAN", "CAT_OCEAN", "PPT_RAIN" );
    check( landscape::ocean, 20, 70, "BIOME_LUKEWARM_OCEAN", "CAT_OCEAN", "PPT_RAIN" );
    check( landscape::ocean, 12, 70, "BIOME_OCEAN", "CAT_OCEAN", "PPT_RAIN" );
    check( landscape::ocean, 4, 70, "BIOME_COLD_OCEAN", "CAT_OCEAN", "PPT_RAIN" );
    check( landscape::ocean, -2, 70, "BIOME_FROZEN_OCEAN", "CAT_OCEAN", "PPT_SNOW" );
    check( landscape::lake, -2, 60, "BIOME_FROZEN_RIVER", "CAT_RIVER", "PPT_SNOW" );
    check( landscape::beach, -2, 40, "BIOME_SNOWY_BEACH", "CAT_BEACH", "PPT_SNOW" );
    check( landscape::forest, -2, 50, "BIOME_SNOWY_TAIGA", "CAT_TAIGA", "PPT_SNOW" );
    check( landscape::forest, 4, 50, "BIOME_TAIGA", "CAT_TAIGA", "PPT_RAIN" );
    check( landscape::coastal_wetland, 24, 80, "BIOME_MANGROVE_SWAMP", "CAT_SWAMP", "PPT_RAIN" );
    check( landscape::wetland, 24, 80, "BIOME_SWAMP", "CAT_SWAMP", "PPT_RAIN" );
    check( landscape::coastal_wetland, 12, 80, "BIOME_SWAMP", "CAT_SWAMP", "PPT_RAIN" );
    check( landscape::underground, 12, 80, "BIOME_DRIPSTONE_CAVES", "CAT_UNDERGROUND", "PPT_NONE" );
    CHECK( biome_constant( "BIOME_NOT_IN_CDDA" ) == -1 );
}

TEST_CASE( "fp3d_sky_follows_native_day_twilight_and_night", "[fp3d][sky]" )
{
    const auto time = calendar::turn;
    const auto day = fp3d_sky::sample( calendar::turn_zero + 12_hours, true );
    const auto night = fp3d_sky::sample( calendar::turn_zero, true );
    const auto dusk = fp3d_sky::sample( sunset( calendar::turn_zero ), true );
    CHECK( day.visible );
    CHECK( day.daylight > .9f );
    CHECK( day.sun_y > 0 );
    CHECK( night.daylight < .01f );
    CHECK( night.sun_y < 0 );
    CHECK( dusk.twilight > .9f );
    CHECK( dusk.daylight > night.daylight );
    CHECK( dusk.daylight < day.daylight );
    CHECK( day.sun_x * day.sun_x + day.sun_y * day.sun_y + day.sun_z * day.sun_z == Approx( 1 ) );
    CHECK( calendar::turn == time );
    CHECK_FALSE( fp3d_sky::sample( calendar::turn_zero + 12_hours, false ).visible );
    // Repainting does not animate a second clock while the game is paused.
    const auto repeated = fp3d_sky::sample( calendar::turn_zero + 12_hours, true );
    CHECK( repeated.sun_x == day.sun_x );
    CHECK( repeated.sun_y == day.sun_y );
    CHECK( repeated.sun_z == day.sun_z );
}
TEST_CASE( "fp3d_sky_is_hidden_indoors_and_while_blind", "[fp3d][sky][vision]" )
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms p( 65, 65, 0 );
    you.setpos( here, p );
    here.ter_set( p, ter_str_id( "t_grass" ) );
    REQUIRE( here.ter( p ) == ter_str_id( "t_grass" ) );
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0 );
    REQUIRE( here.is_outside( p ) );
    CHECK( fp3d_snapshot::capture( you, here ).sky.visible );
    you.add_effect( efftype_id( "blind" ), 1_minutes );
    REQUIRE( you.is_blind() );
    CHECK_FALSE( fp3d_snapshot::capture( you, here ).sky.visible );
    you.remove_effect( efftype_id( "blind" ) );
    REQUIRE( here.ter_set( p, ter_str_id( "t_floor" ) ) );
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0 );
    REQUIRE_FALSE( here.is_outside( p ) );
    CHECK_FALSE( fp3d_snapshot::capture( you, here ).sky.visible );
}
#endif
