#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "cata_catch.h"
#include "cata_path.h"
#include "cata_scope_helpers.h"
#include "worldfactory.h"

TEST_CASE( "world_create_timestamp" )
{
    std::unique_ptr<WORLD> world = std::make_unique<WORLD>();
    REQUIRE( world->create_timestamp() );
    INFO( world->timestamp );
    CHECK( world->timestamp.size() + 1 == sizeof( "yyyymmddHHMMSS123456789" ) );
    for( const char ch : world->timestamp ) {
        CHECK( ch >= '0' );
        CHECK( ch <= '9' );
    }
}

TEST_CASE( "classic_world_lists_only_current_character_save_files", "[world][savegame]" )
{
    const bool compressed = GENERATE( false, true );
    WORLD world( "classic-save-list-test" );
    REQUIRE( world.create_timestamp() );
    world.world_name += world.timestamp;
    const auto dir = world.folder_path().get_unrelative_path();
    // Never reuse, modify or remove a pre-existing world directory.
    REQUIRE( std::filesystem::create_directory( dir ) );
    const on_out_of_scope cleanup( [&dir]() {
        std::error_code ec;
        std::filesystem::remove_all( dir, ec );
    } );

    const auto put = [&]( const std::string &filename ) {
        std::ofstream out( dir / filename );
        out << "{}";
        out.close();
        REQUIRE( out.good() );
    };
    if( compressed ) {
        put( "maps.dict" );
    }
    REQUIRE( world.has_compression_enabled() == compressed );
    const auto character = save_t::from_save_id( "Rae.sav.Smith" );
    const auto ghost = save_t::from_save_id( "Backup only" );
    const std::string suffix = compressed ? ".sav.zzip" : ".sav";
    put( character.base_path() + suffix );
    put( character.base_path() + suffix + ".bak" );
    put( ghost.base_path() + suffix + ".tmp" );
    put( ghost.base_path() + ( compressed ? ".sav" : ".sav.zzip" ) );
    REQUIRE( std::filesystem::create_directory( dir / ( ghost.base_path() + suffix ) ) );

    world.refresh_character_saves();
    world.refresh_character_saves();
    REQUIRE( world.world_saves.size() == 1 );
    CHECK( world.save_exists( character ) );
    CHECK_FALSE( world.save_exists( ghost ) );
}
