#include "fp3d_iris_pack.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <charconv>
#include <cctype>
#include <fstream>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string_view>

#include "catacharset.h"
#include "fp3d_shader_archive.h"

namespace fp3d_iris
{
namespace
{
namespace fs = std::filesystem;

std::optional<shader_stage> stage_for( std::string_view extension )
{
    constexpr std::pair<std::string_view, shader_stage> stages[] = {
        { ".vsh", shader_stage::vertex }, { ".fsh", shader_stage::fragment },
        { ".gsh", shader_stage::geometry }, { ".tcs", shader_stage::tess_control },
        { ".tes", shader_stage::tess_evaluation }, { ".csh", shader_stage::compute }
    };
    for( const auto &[suffix, stage] : stages ) {
        if( extension == suffix ) {
            return stage;
        }
    }
    return std::nullopt;
}

bool program_name( std::string_view name )
{
    if( name == "dh_terrain" || name == "dh_water" || name == "dh_shadow" || name == "dh_generic" ||
        name == "shadow" || name == "final" || name.substr( 0, 8 ) == "gbuffers" ||
        name.substr( 0, 7 ) == "shadow_" ) {
        return true;
    }
    for( const std::string_view prefix : { "setup", "begin", "shadowcomp", "prepare", "deferred",
                                          "composite" } ) {
        if( name.substr( 0, prefix.size() ) == prefix ) {
            const auto suffix = name.substr( prefix.size() );
            if( suffix.empty() || ( suffix[0] >= '0' && suffix[0] <= '9' ) ||
                suffix[0] == '_' ) {
                return true;
            }
        }
    }
    return false;
}

bool directory_entries( const fs::path &path, std::vector<std::string> &entries )
{
    std::error_code error;
    fs::recursive_directory_iterator it( path, error );
    for( ; !error && it != fs::recursive_directory_iterator(); it.increment( error ) ) {
        const auto status = it->symlink_status( error );
        if( error ) {
            return false;
        }
        if( it.depth() >= 12 ) {
            it.disable_recursion_pending();
        }
        if( fs::is_regular_file( status ) ) {
            if( entries.size() >= 8192 ) {
                return false;
            }
            entries.push_back( it->path().lexically_relative( path ).generic_u8string() );
        }
    }
    return !error;
}

bool text_file( std::string_view name )
{
    const auto dot = name.rfind( '.' );
    if( dot == std::string_view::npos ) {
        return false;
    }
    const auto extension = name.substr( dot );
    return stage_for( extension ).has_value() || extension == ".glsl" || extension == ".inc" ||
           extension == ".properties" || extension == ".lang";
}

bool within_root( const fs::path &path )
{
    return !path.empty() && !path.has_root_path() && *path.begin() != "..";
}

void strip_space( std::string_view &text )
{
    const auto start = text.find_first_not_of( " \t\r" );
    text.remove_prefix( start == std::string_view::npos ? text.size() : start );
}

std::string directive_line( std::string line, bool &comment )
{
    bool quoted = false;
    for( size_t i = 0; i < line.size(); ++i ) {
        if( comment ) {
            const bool end = line.compare( i, 2, "*/" ) == 0;
            line[i] = ' ';
            if( end ) {
                line[++i] = ' ';
                comment = false;
            }
        } else if( line[i] == '"' ) {
            quoted = !quoted;
        } else if( !quoted && line.compare( i, 2, "//" ) == 0 ) {
            line.resize( i );
            break;
        } else if( !quoted && line.compare( i, 2, "/*" ) == 0 ) {
            line[i] = line[i + 1] = ' ';
            ++i;
            comment = true;
        }
    }
    return line;
}

struct found_shader_option {
    shader_option option;
    shader_option_location location;
};

std::optional<found_shader_option> shader_option_on_line( const std::string &line, size_t offset )
{
    static const std::regex define(
        R"(^[ \t]*(//[ \t]*)?(#[ \t]*define[ \t]+([A-Za-z_][A-Za-z_0-9]*))(?:[ \t]+([^ \t/]+))?[ \t]*(?://[ \t]*(.*))?$)" );
    static const std::regex constant(
        R"(^[ \t]*const[ \t]+(?:int|uint|float|bool)[ \t]+([A-Za-z_][A-Za-z_0-9]*)[ \t]*=[ \t]*([^ \t;]+)[ \t]*;[ \t]*//[ \t]*(.*)$)" );
    static const std::regex token(
        R"((?:[A-Za-z_][A-Za-z_0-9]*|[+-]?(?:0[xX][A-Fa-f0-9]+|(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)[uUfF]?))" );
    std::smatch match;
    shader_option result;
    std::string name;
    size_t from = 0;
    size_t count = 0;
    if( line.find( '#' ) != line.npos && std::regex_match( line, match, define ) ) {
        name = match[3].str();
        result.toggle = !match[4].matched;
        result.description = match[5].str();
        if( result.toggle ) {
            result.default_value = match[1].matched ? "false" : "true";
            result.values = { "false", "true" };
            from = match[1].matched ? match.position( 1 ) : match.position( 2 );
            count = match.length( 1 );
        } else if( !match[1].matched ) {
            result.default_value = match[4].str();
            from = match.position( 4 );
            count = match.length( 4 );
        }
    } else if( line.find( "const" ) != line.npos && std::regex_match( line, match, constant ) ) {
        name = match[1].str();
        result.default_value = match[2].str();
        result.description = match[3].str();
        from = match.position( 2 );
        count = match.length( 2 );
    }
    if( name.empty() || result.default_value.empty() ) {
        return std::nullopt;
    }
    if( !result.toggle ) {
        const size_t end = result.description.find( ']' );
        if( result.description.empty() || result.description.front() != '[' ||
            end == result.description.npos || !std::regex_match( result.default_value, token ) ) {
            return std::nullopt;
        }
        std::istringstream values( result.description.substr( 1, end - 1 ) );
        result.description.erase( 0, end + 1 );
        for( std::string value; values >> value; ) {
            if( !std::regex_match( value, token ) ) {
                return std::nullopt;
            }
            if( !result.accepts( value ) ) {
                result.values.push_back( std::move( value ) );
            }
        }
        if( !result.accepts( result.default_value ) ) {
            result.values.insert( result.values.begin(), result.default_value );
        }
        if( result.values.size() < 2 ) {
            return std::nullopt;
        }
    }
    const auto description = result.description.find_first_not_of( " \t" );
    result.description.erase( 0, description );
    return found_shader_option{ std::move( result ), { std::move( name ), offset + from, count } };
}
} // namespace

bool shader_option::accepts( const std::string &value ) const
{
    return std::find( values.begin(), values.end(), value ) != values.end();
}

std::string shader_setting_label( const pack_properties &properties, std::string_view language,
                                  const std::string &key, const std::string &fallback )
{
    std::string normalized( language );
    std::transform( normalized.begin(), normalized.end(), normalized.begin(), []( unsigned char ch ) {
        return ch == '-' ? '_' : static_cast<char>( std::tolower( ch ) );
    } );
    const auto base = normalized.substr( 0, normalized.find( '_' ) );
    const auto in_locale = [&]( const std::string &locale ) -> const std::string * {
        const auto dictionary = properties.translations.find( locale );
        if( dictionary == properties.translations.end() ) {
            return nullptr;
        }
        const auto value = dictionary->second.find( key );
        return value == dictionary->second.end() || value->second.empty() ? nullptr : &value->second;
    };
    const auto *translated = in_locale( normalized );
    if( !translated && !base.empty() ) {
        translated = in_locale( base );
        if( !translated ) {
            const auto prefix = base + "_";
            for( auto it = properties.translations.lower_bound( prefix );
                 it != properties.translations.end() && it->first.compare( 0, prefix.size(), prefix ) == 0;
                 ++it ) {
                if( ( translated = in_locale( it->first ) ) ) {
                    break;
                }
            }
        }
    }
    if( !translated ) {
        translated = in_locale( "en_us" );
    }
    if( !translated ) {
        return fallback;
    }
    const auto read_unit = [&]( size_t index, uint32_t &unit ) {
        if( translated->size() - index < 6 || translated->compare( index, 2, "\\u" ) != 0 ) {
            return false;
        }
        const auto end = translated->data() + index + 6;
        const auto parsed = std::from_chars( end - 4, end, unit, 16 );
        return parsed.ec == std::errc{} && parsed.ptr == end;
    };
    std::string result;
    for( size_t i = 0; i < translated->size(); ) {
        uint32_t unit = 0;
        if( !read_unit( i, unit ) ) {
            result += ( *translated )[i++];
            continue;
        }
        i += 6;
        if( unit >= 0xd800 && unit <= 0xdbff ) {
            uint32_t low = 0;
            if( read_unit( i, low ) && low >= 0xdc00 && low <= 0xdfff ) {
                unit = 0x10000 + ( ( unit - 0xd800 ) << 10 ) + low - 0xdc00;
                i += 6;
            }
        }
        result += utf32_to_utf8( !unit || ( unit >= 0xd800 && unit <= 0xdfff ) ? 0xfffd : unit );
    }
    // Minecraft formats labels with section-sign codes; ImGui uses plain UTF-8.
    // Remove known formatting codes without stripping a literal section sign.
    const auto plain_text = []( const std::string &input ) {
        std::string output;
        output.reserve( input.size() );
        static constexpr std::string_view codes = "0123456789abcdefklmnorx";
        for( size_t i = 0; i < input.size(); ) {
            if( i + 2 < input.size() &&
                static_cast<unsigned char>( input[i] ) == 0xc2 &&
                static_cast<unsigned char>( input[i + 1] ) == 0xa7 &&
                codes.find( static_cast<char>( std::tolower(
                                static_cast<unsigned char>( input[i + 2] ) ) ) ) != codes.npos ) {
                i += 3;
            } else {
                output += input[i++];
            }
        }
        return output;
    };
    return plain_text( result );
}

shader_settings inspect_shader_settings( const pack_text &pack, const pack_properties &properties )
{
    shader_settings result;
    std::set<std::string> explicit_options( properties.sliders.begin(), properties.sliders.end() );
    for( const auto &[name, entries] : properties.screens ) {
        explicit_options.insert( entries.begin(), entries.end() );
    }
    for( const auto &[name, entries] : properties.profiles ) {
        for( const auto &entry : entries ) {
            const std::string token = entry.front() == '!' ? entry.substr( 1 ) : entry;
            explicit_options.insert( token.substr( 0, token.find_first_of( ":=" ) ) );
        }
    }
    std::set<std::string> referenced, conflicting;
    static const std::regex conditional(
        R"((?:^[ \t]*#[ \t]*ifn?def[ \t]+|\bdefined[ \t]*\(?[ \t]*)([A-Za-z_][A-Za-z_0-9]*))" );
    static const std::regex file_guard(
        R"(^[ \t]*#[ \t]*(?:ifndef[ \t]+|if[ \t]+![ \t]*defined[ \t]*\(?[ \t]*)([A-Za-z_][A-Za-z_0-9]*)[ \t]*\)?[ \t]*$)" );
    for( const auto &[file, source] : pack.files ) {
        const auto extension = fs::u8path( file ).extension().u8string();
        if( extension != ".glsl" && extension != ".inc" && !stage_for( extension ) ) {
            continue;
        }
        bool comment = false;
        bool first_code = true;
        std::string guard;
        size_t offset = 0;
        std::istringstream lines( source );
        for( std::string line; std::getline( lines, line ); ) {
            const size_t line_offset = offset;
            offset += line.size() + 1;
            if( !line.empty() && line.back() == '\r' ) {
                line.pop_back();
            }
            const bool in_comment = comment;
            const auto visible = directive_line( line, comment );
            if( line.size() > 8192 ) {
                continue;
            }
            const size_t content = visible.find_first_not_of( " \t" );
            if( content != visible.npos ) {
                if( first_code && visible.compare( content, 8, "#version" ) != 0 ) {
                    std::smatch match;
                    if( std::regex_match( visible, match, file_guard ) ) {
                        guard = match[1].str();
                    }
                    first_code = false;
                }
                if( visible[content] == '#' && visible.find( "if", content + 1 ) != visible.npos ) {
                    for( std::sregex_iterator it( visible.begin(), visible.end(), conditional ), last;
                         it != last; ++it ) {
                        referenced.insert( ( *it )[1].str() );
                    }
                }
            }
            if( in_comment || comment ) {
                continue;
            }
            auto found = shader_option_on_line( line, line_offset );
            if( !found || found->location.name == guard ) {
                continue;
            }
            const auto &name = found->location.name;
            const auto [entry, inserted] = result.options.try_emplace( name, found->option );
            if( !inserted && ( entry->second.default_value != found->option.default_value ||
                               entry->second.values != found->option.values ||
                               entry->second.toggle != found->option.toggle ) ) {
                conflicting.insert( name );
            }
            result.locations[file].push_back( std::move( found->location ) );
        }
    }
    for( auto it = result.options.begin(); it != result.options.end(); ) {
        const auto &name = it->first;
        const bool explicit_option = explicit_options.count( name );
        if( conflicting.count( name ) ) {
            if( explicit_option ) {
                result.diagnostics.push_back( "Conflicting Iris option declarations: " + name );
            }
            it = result.options.erase( it );
        } else if( it->second.toggle && !explicit_option && !referenced.count( name ) ) {
            it = result.options.erase( it );
        } else {
            ++it;
        }
    }

    std::set<std::string> active, invalid;
    const auto resolve_profile = [&]( const auto &self, const std::string &name ) -> bool {
        if( result.profiles.count( name ) ) {
            return true;
        }
        const auto entries = properties.profiles.find( name );
        if( entries == properties.profiles.end() || invalid.count( name ) ||
            active.size() == 64 || !active.insert( name ).second ) {
            return false;
        }
        shader_profile profile;
        for( const auto &entry : entries->second ) {
            if( entry.compare( 0, 8, "profile." ) == 0 ) {
                const auto inherited = entry.substr( 8 );
                if( !self( self, inherited ) ) {
                    active.erase( name );
                    invalid.insert( name );
                    return false;
                }
                const auto &base = result.profiles.at( inherited );
                for( const auto &[key, value] : base.values ) {
                    profile.values.insert_or_assign( key, value );
                }
                for( const auto &[key, enabled] : base.programs ) {
                    profile.programs.insert_or_assign( key, enabled );
                }
                continue;
            }
            const bool disabled = entry.front() == '!';
            const std::string token = disabled ? entry.substr( 1 ) : entry;
            if( token.compare( 0, 8, "program." ) == 0 ) {
                profile.programs[token.substr( 8 )] = !disabled;
                continue;
            }
            const auto separator = token.find_first_of( ":=" );
            const auto option = result.options.find( token.substr( 0, separator ) );
            const std::string value = separator == token.npos ? ( disabled ? "false" : "true" ) :
                                      token.substr( separator + 1 );
            if( option == result.options.end() || !option->second.accepts( value ) ) {
                result.diagnostics.push_back( "Invalid Iris profile option in " + name + ": " + entry );
                continue;
            }
            profile.values[option->first] = value;
        }
        active.erase( name );
        result.profiles.emplace( name, std::move( profile ) );
        return true;
    };
    for( const auto &[name, entries] : properties.profiles ) {
        if( !resolve_profile( resolve_profile, name ) ) {
            result.diagnostics.push_back( "Invalid or cyclic Iris profile: " + name );
        }
    }
    return result;
}

void configure_pack_source( pack_source &pack, shader_configuration configuration )
{
    const auto profile = pack.settings.profiles.find( configuration.profile );
    if( profile == pack.settings.profiles.end() ) {
        configuration.profile.clear();
    } else {
        pack.effective_options = profile->second;
    }
    for( auto it = configuration.overrides.begin(); it != configuration.overrides.end(); ) {
        const auto option = pack.settings.options.find( it->first );
        if( option == pack.settings.options.end() || !option->second.accepts( it->second ) ) {
            it = configuration.overrides.erase( it );
        } else {
            pack.effective_options.values.insert_or_assign( it->first, it->second );
            ++it;
        }
    }
    pack.configuration = std::move( configuration );
    if( pack.effective_options.values.empty() ) {
        return;
    }
    for( const auto &[file, locations] : pack.settings.locations ) {
        auto &source = pack.text.files.at( file );
        for( auto it = locations.rbegin(); it != locations.rend(); ++it ) {
            const auto value = pack.effective_options.values.find( it->name );
            if( value == pack.effective_options.values.end() ) {
                continue;
            }
            const auto &option = pack.settings.options.at( it->name );
            if( value->second != option.default_value ) {
                const std::string replacement = option.toggle ?
                                                ( value->second == "true" ? "" : "//" ) : value->second;
                source.replace( it->offset, it->length, replacement );
            }
        }
    }
}

bool shader_menu_item_hidden( const pack_source &pack, std::string_view item )
{
    // The exact Photon menu signature also works for a renamed ZIP or extracted pack.
    const auto photonics_page = pack.properties.screens.find( "photonics" );
    if( photonics_page == pack.properties.screens.end() ||
        std::find( photonics_page->second.begin(), photonics_page->second.end(),
                   "PHOTONICS_ENABLED" ) == photonics_page->second.end() ||
        !pack.properties.screens.count( "light_nether" ) ||
        !pack.properties.screens.count( "light_end" ) ) {
        return false;
    }
    // CDDA runs the Overworld-compatible route and has no Photonics mod,
    // Nether portal surface or Minecraft enchantment overlay.
    constexpr std::string_view hidden[] = {
        "[light_nether]", "[nether_color]", "[light_end]", "[end_light_color]", "[end_ambient_color]",
        "NETHER_FOG_INTENSITY", "LPV_VL_INTENSITY_NETHER", "LPV_VL_INTENSITY_END",
        "END_GLOW", "END_SUN_EFFECT", "FANCY_NETHER_PORTAL", "ENCHANTMENT_GLINT_BRIGHTNESS",
        "[photonics]", "[photonics_sharp]", "[photonics_restir]"
    };
    return item.substr( 0, 7 ) == "NETHER_" || item.substr( 0, 4 ) == "END_" ||
           item.substr( 0, 10 ) == "PHOTONICS_" ||
           std::find( std::begin( hidden ), std::end( hidden ), item ) != std::end( hidden );
}

pack_inventory inspect_pack( const std::filesystem::path &path )
{
    std::error_code error;
    std::vector<std::string> entries;
    const bool directory = fs::is_directory( path, error );
    if( error || !( directory ? directory_entries( path, entries ) :
                    fp3d_shader_archive::list_entries( path, entries ) ) ) {
        return { "Cannot read shader pack: " + path.u8string(), {}, {}, {} };
    }
    std::set<std::string> roots;
    for( const auto &entry : entries ) {
        const auto slash = entry.find( '/' );
        if( slash == std::string::npos ) {
            continue;
        }
        if( entry.compare( 0, 8, "shaders/" ) == 0 ) {
            roots.emplace( "shaders/" );
        } else if( entry.compare( slash + 1, 8, "shaders/" ) == 0 ) {
            roots.emplace( entry.substr( 0, slash + 9 ) );
        }
    }
    if( roots.size() != 1 ) {
        return { roots.empty() ? "No shaders folder found" : "Multiple shaders folders found", {}, {}, {} };
    }
    pack_inventory pack;
    pack.shader_root = *roots.begin();
    for( const auto &entry : entries ) {
        if( entry.compare( 0, pack.shader_root.size(), pack.shader_root ) != 0 ) {
            continue;
        }
        const std::string file = entry.substr( pack.shader_root.size() );
        pack.files.push_back( file );
        const auto dot = file.rfind( '.' );
        const auto slash = file.rfind( '/' );
        if( dot == std::string::npos ||
            ( slash != std::string::npos && ( dot < slash || file.find( '/' ) != slash ) ) ) {
            continue;
        }
        const size_t start = slash == std::string::npos ? 0 : slash + 1;
        const std::string_view name( file.data() + start, dot - start );
        if( const auto stage = stage_for( std::string_view( file ).substr( dot ) );
            stage && program_name( name ) ) {
            pack.programs[file.substr( 0, dot )].emplace( *stage, file );
        }
    }
    std::sort( pack.files.begin(), pack.files.end() );
    if( std::adjacent_find( pack.files.begin(), pack.files.end() ) != pack.files.end() ) {
        return { "Duplicate shader pack file", {}, {}, {} };
    }
    if( pack.programs.empty() ) {
        pack.error = "No shader programs found";
    }
    return pack;
}

pack_text load_pack_text( const fs::path &path, const pack_inventory &inventory )
{
    if( !inventory.error.empty() ) {
        return { inventory.error, {} };
    }
    pack_text result;
    std::map<std::string, std::string> entries;
    for( const auto &file : inventory.files ) {
        if( text_file( file ) ) {
            entries.emplace( inventory.shader_root + file, std::string{} );
        }
    }
    std::error_code error;
    if( fs::is_directory( path, error ) ) {
        const auto package_root = fs::canonical( path, error );
        if( error ) {
            return { "Cannot resolve shader pack directory", {} };
        }
        const auto root = fs::canonical( path / fs::u8path( inventory.shader_root ), error );
        if( error || !within_root( root.lexically_relative( package_root ) ) ) {
            return { "Cannot resolve shaders directory", {} };
        }
        size_t remaining = 16 * 1024 * 1024;
        for( auto &[name, contents] : entries ) {
            const auto file = fs::canonical( path / fs::u8path( name ), error );
            if( error || !within_root( file.lexically_relative( root ) ) ) {
                return { "Shader text escapes source directory: " + name, {} };
            }
            const auto size = fs::file_size( file, error );
            if( error || size > 256 * 1024 || size > remaining ) {
                return { "Cannot read shader text: " + name, {} };
            }
            contents.resize( size );
            std::ifstream input( file, std::ios::binary );
            if( !input.read( contents.data(), contents.size() ) || contents.find( '\0' ) != std::string::npos ) {
                return { "Cannot read shader text: " + name, {} };
            }
            remaining -= size;
        }
    } else {
        std::string failed;
        if( error || !fp3d_shader_archive::read_text_entries( path, entries, failed ) ) {
            return { failed.empty() ? "Cannot read shader archive" : "Cannot read shader text: " + failed, {} };
        }
    }
    for( auto &[name, contents] : entries ) {
        if( contents.compare( 0, 3, "\xef\xbb\xbf" ) == 0 ) {
            contents.erase( 0, 3 );
        }
        result.files.emplace( name.substr( inventory.shader_root.size() ), std::move( contents ) );
    }
    return result;
}

bool read_pack_asset( const pack_source &pack, const std::string &name, std::string &data )
{
    if( !std::binary_search( pack.inventory.files.begin(), pack.inventory.files.end(), name ) ) {
        return false;
    }
    std::error_code error;
    if( !fs::is_directory( pack.path, error ) ) {
        return !error && fp3d_shader_archive::read_binary_entry( pack.path,
                pack.inventory.shader_root + name, data );
    }
    const auto package = fs::canonical( pack.path, error );
    if( error ) {
        return false;
    }
    const auto root = fs::canonical( package / fs::u8path( pack.inventory.shader_root ), error );
    if( error || !within_root( root.lexically_relative( package ) ) ) {
        return false;
    }
    const auto file = fs::canonical( root / fs::u8path( name ), error );
    if( error || !within_root( file.lexically_relative( root ) ) ) {
        return false;
    }
    const auto size = fs::file_size( file, error );
    if( error || !size || size > 16 * 1024 * 1024 ) {
        return false;
    }
    data.resize( size );
    std::ifstream input( file, std::ios::binary );
    return static_cast<bool>( input.read( data.data(), data.size() ) );
}

bool preserve_native_dh_vertex_positions( std::string &source )
{
    // Photon's Minecraft grid snap can flip a CDDA half-tile edge between
    // two positions. Apply this before selecting or invoking a compiler.
    static const std::regex grid(
        R"glsl(\bvec3\s+camera_offset\s*=\s*fract\(\s*cameraPosition\s*\)\s*;\s*)glsl"
        R"glsl(vec3\s+pos\s*=\s*gl_Vertex\s*\.\s*xyz\s*;\s*)glsl"
        R"glsl((pos\s*=\s*floor\(\s*pos\s*\+\s*camera_offset\s*\+\s*0?\.50*\s*\)\s*-\s*camera_offset\s*;)\s*)glsl"
        R"glsl(pos\s*=\s*transform\(\s*gl_ModelViewMatrix\s*,\s*pos\s*\)\s*;\s*)glsl"
        R"glsl(scene_pos\s*=\s*transform\(\s*gbufferModelViewInverse\s*,\s*pos\s*\)\s*;\s*)glsl"
        R"glsl(vec4\s+clip_pos\s*=\s*dhProjection\s*\*\s*vec4\(\s*pos\s*,\s*1\.0\s*\)\s*;)glsl" );
    std::smatch match;
    if( !std::regex_search( source, match, grid ) ) {
        return false;
    }
    source.erase( match.position( 1 ), match.length( 1 ) );
    return true;
}

bool use_native_dh_coverage( std::string &source )
{
    // The host clips DH meshes at the loaded map boundary. Photon's additional
    // radial overdraw fade would discard valid tiles outside that rectangle.
    static const std::regex fade(
        R"glsl(\bfloat\s+dh_fade_start_distance\s*=\s*max0\(\s*far\s*-\s*DH_OVERDRAW_DISTANCE\s*-\s*DH_OVERDRAW_FADE_LENGTH\s*\)\s*;\s*)glsl"
        R"glsl(float\s+dh_fade_end_distance\s*=\s*max0\(\s*far\s*-\s*DH_OVERDRAW_DISTANCE\s*\)\s*;\s*)glsl"
        R"glsl(float\s+view_distance\s*=\s*length\(\s*scene_pos\s*\)\s*;\s*)glsl"
        R"glsl(float\s+dither\s*=\s*interleaved_gradient_noise\(\s*gl_FragCoord\.xy\s*,\s*frameCounter\s*\)\s*;\s*)glsl"
        R"glsl(float\s+fade\s*=\s*smoothstep\(\s*dh_fade_start_distance\s*,\s*dh_fade_end_distance\s*,\s*view_distance\s*\)\s*;\s*)glsl"
        R"glsl((if\s*\(\s*dither\s*>\s*fade\s*\)\s*\{\s*discard\s*;\s*return\s*;\s*\}))glsl" );
    std::smatch match;
    if( !std::regex_search( source, match, fade ) ) {
        return false;
    }
    source.erase( match.position( 1 ), match.length( 1 ) );
    return true;
}

bool align_native_dh_water_edges( std::string &source )
{
    // Photon considers a camera-centered distance, while CDDA's near water
    // ends at the edges of the loaded tiles. Match the flat DH plane there.
    static const std::regex fade(
        R"glsl(\bfloat\s+get_water_displacement\(\s*vec3\s+world_pos\s*,\s*float\s+skylight\s*\)\s*\{[^}]*)glsl"
        R"glsl((float\s+fade\s*=\s*cubic_length\(\s*world_pos\.xz\s*-\s*cameraPosition\.xz\s*\)\s*/\s*far\s*;\s*)glsl"
        R"glsl(wave\s*\*=\s*exp2\(\s*-8\.0\s*\*\s*cube\(\s*fade\s*\)\s*\)\s*;))glsl" );
    std::smatch match;
    if( !std::regex_search( source, match, fade ) ) {
        return false;
    }
    const size_t function_start = match.position();
    source.replace( match.position( 1 ), match.length( 1 ),
                    R"glsl(vec2 edge_distance = min(world_pos.xz - cata_iris_near_water_bounds.xy,
                             cata_iris_near_water_bounds.zw - world_pos.xz);
    wave *= smoothstep(0.0, 8.0, min(edge_distance.x, edge_distance.y));)glsl" );
    source.insert( function_start, "uniform vec4 cata_iris_near_water_bounds;\n" );
    return true;
}

expanded_shader expand_includes( const pack_text &pack, const std::string &entry )
{
    if( !pack.error.empty() ) {
        return { pack.error, {}, {} };
    }
    expanded_shader result;
    std::set<std::string> active;
    std::map<std::string, size_t> ids;
    const auto expand = [&]( const auto &self, const std::string &name ) -> bool {
        const auto source = pack.files.find( name );
        if( source == pack.files.end() || active.count( name ) || active.size() >= 64 ) {
            result.error = source == pack.files.end() ? "Missing shader source: " + name :
                           active.count( name ) ? "Cyclic shader include: " + name :
                           "Shader include depth exceeds limit at: " + name;
            return false;
        }
        active.insert( name );
        const auto [id, inserted] = ids.try_emplace( name, ids.size() );
        if( inserted ) {
            result.source_paths.push_back( name );
        }
        if( active.size() > 1 ) {
            result.source += "#line 1 " + std::to_string( id->second ) + "\n";
        }
        std::istringstream stream( source->second );
        std::string line;
        bool comment = false;
        size_t number = 0;
        while( std::getline( stream, line ) ) {
            ++number;
            const auto visible = directive_line( line, comment );
            std::string_view directive( visible );
            strip_space( directive );
            if( !directive.empty() && directive.front() == '#' ) {
                directive.remove_prefix( 1 );
                strip_space( directive );
            } else {
                directive = {};
            }
            if( directive.substr( 0, 7 ) == "include" && ( directive.size() == 7 ||
                directive[7] == '"' || directive[7] == ' ' || directive[7] == '\t' ) ) {
                directive.remove_prefix( 7 );
                strip_space( directive );
                const auto closing = directive.find( '"', 1 );
                const auto location = name + ":" + std::to_string( number );
                if( directive.empty() || directive.front() != '"' || closing == std::string_view::npos ||
                    closing == 1 || comment || directive.find_first_not_of( " \t\r", closing + 1 ) !=
                    std::string_view::npos ) {
                    result.error = location + ": invalid shader include";
                    return false;
                }
                const auto include = directive.substr( 1, closing - 1 );
                const bool rooted = include.front() == '/';
                const auto target = fs::u8path( rooted ? include.substr( 1 ) : include );
                const auto relative = ( rooted ? target : fs::u8path( name ).parent_path() / target ).lexically_normal();
                if( include.find_first_of( "\\:" ) != std::string_view::npos || target.has_root_path() ||
                    !within_root( relative ) ) {
                    result.error = location + ": shader include escapes source directory";
                    return false;
                }
                // Preserve a leading comment terminator before replacing the directive.
                result.source.append( line, 0, visible.find( '#' ) );
                result.source += '\n';
                if( !self( self, relative.generic_u8string() ) ) {
                    result.error = location + ": " + result.error;
                    return false;
                }
                result.source += "#line " + std::to_string( number + 1 ) + " " +
                                 std::to_string( id->second ) + "\n";
            } else {
                result.source += line + '\n';
            }
            if( result.source.size() > 4 * 1024 * 1024 ) {
                result.error = "Expanded shader exceeds size limit: " + name;
                return false;
            }
        }
        active.erase( name );
        return true;
    };
    if( !expand( expand, entry ) ) {
        result.source.clear();
        result.source_paths.clear();
    }
    return result;
}
} // namespace fp3d_iris
#endif
