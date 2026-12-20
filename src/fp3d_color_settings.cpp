#include "fp3d_color_settings.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <sstream>

#include "cata_path.h"
#include "cata_utility.h"
#include "color.h"
#include "json.h"
#include "json_loader.h"

namespace fp3d_ui
{
color_overrides read_colors( const color_manager &colors )
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    colors.serialize( out );
    color_overrides result;
    for( const JsonObject entry : json_loader::from_string( buffer.str() ).get_array() ) {
        result.emplace( entry.get_string( "name" ), std::make_pair( entry.get_string( "custom" ),
                        entry.get_string( "invertcustom" ) ) );
    }
    return result;
}

static bool valid_colors( const color_manager &colors, const color_overrides &edits )
{
    const auto known = [&]( const std::string &name ) {
        return !name.empty() &&
               colors.id_to_name( colors.name_to_id( name, report_color_error::no ) ) == name;
    };
    for( const auto &[name, entry] : edits ) {
        if( !known( name ) || ( !entry.first.empty() && !known( entry.first ) ) ||
            ( !entry.second.empty() && !known( entry.second ) ) ) {
            return false;
        }
    }
    return true;
}

bool load_color_template( const color_manager &colors, const cata_path &path, color_overrides &edits )
{
    color_overrides draft;
    try {
        for( const JsonObject entry : json_loader::from_path( path ).get_array() ) {
            draft[entry.get_string( "name" )] = { entry.get_string( "custom" ), entry.get_string( "invertcustom" ) };
        }
    } catch( const std::exception & ) {
        return false;
    }
    if( !valid_colors( colors, draft ) ) {
        return false;
    }
    edits = std::move( draft );
    return true;
}

bool save_colors( color_manager &colors, const cata_path &path, const color_overrides &edits )
{
    if( !valid_colors( colors, edits ) ) {
        return false;
    }
    // The classic color editor runs a blocking input loop. Use its file format and
    // reload path without pausing the guest's network processing.
    if( !write_to_file( path, [&]( std::ostream &stream ) {
        JsonOut out( stream );
        out.start_array();
        for( const auto &[name, entry] : edits ) {
            if( entry.first.empty() && entry.second.empty() ) {
                continue;
            }
            out.start_object();
            out.member( "name", name );
            out.member( "custom", entry.first );
            out.member( "invertcustom", entry.second );
            out.end_object();
        }
        out.end_array();
    }, nullptr ) ) {
        return false;
    }
    color_manager updated;
    updated.load_default();
    updated.load_custom( path );
    colors = std::move( updated );
    return true;
}
}
#endif
