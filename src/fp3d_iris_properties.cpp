#include "fp3d_iris_properties.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <sstream>

#include "fp3d_iris_pack.h"

namespace fp3d_iris
{
namespace
{
constexpr std::string_view whitespace = " \t\f\r";

std::string_view left_trim( std::string_view text )
{
    const auto start = text.find_first_not_of( whitespace );
    return start == text.npos ? std::string_view{} : text.substr( start );
}

std::string unescape( std::string_view text )
{
    std::string output;
    for( size_t i = 0; i < text.size(); ++i ) {
        if( text[i] != '\\' || i + 1 == text.size() ) {
            output += text[i];
            continue;
        }
        switch( const char next = text[++i]; next ) {
            case 't': output += '\t'; break;
            case 'n': output += '\n'; break;
            case 'r': output += '\r'; break;
            case 'f': output += '\f'; break;
            // Preserve Unicode escape text for later decoding.
            case 'u': output += "\\u"; break;
            default: output += next; break;
        }
    }
    return output;
}

std::vector<std::string> words( const std::string &value )
{
    std::istringstream input( value );
    std::vector<std::string> result;
    for( std::string word; input >> word; ) {
        result.push_back( std::move( word ) );
    }
    return result;
}

std::string color_buffer_name( std::string_view name )
{
    const auto alias = std::find( color_buffer_aliases.begin(), color_buffer_aliases.end(), name );
    if( alias != color_buffer_aliases.end() ) {
        return "colortex" + std::to_string( alias - color_buffer_aliases.begin() );
    }
    constexpr std::string_view prefix = "colortex";
    if( name.substr( 0, prefix.size() ) != prefix || name.size() <= prefix.size() ) {
        return {};
    }
    unsigned slot = 0;
    const auto end = name.data() + name.size();
    const auto index = std::from_chars( name.data() + prefix.size(), end, slot );
    return index.ec == std::errc{} && index.ptr == end && slot < 32 ?
           "colortex" + std::to_string( slot ) : std::string{};
}

std::optional<buffer_dimension> parse_dimension( const std::string &token )
{
    const char *start = token.data() + ( !token.empty() && token.front() == '+' );
    const char *end = token.data() + token.size();
    if( token.find( '.' ) != token.npos ) {
        float value = 0;
        const auto number = std::from_chars( start, end, value );
        if( number.ec == std::errc{} && number.ptr == end && std::isfinite( value ) && value > 0 ) {
            return buffer_dimension{ value, true };
        }
    } else {
        std::int32_t value = 0;
        const auto number = std::from_chars( start, end, value );
        if( number.ec == std::errc{} && number.ptr == end && value > 0 ) {
            return buffer_dimension{ static_cast<double>( value ), false };
        }
    }
    return std::nullopt;
}

bool identifier( std::string_view name )
{
    const auto letter = []( unsigned char c ) {
        return ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || c == '_';
    };
    return !name.empty() && letter( name.front() ) &&
    std::all_of( name.begin() + 1, name.end(), [&]( unsigned char c ) {
        return letter( c ) || ( c >= '0' && c <= '9' );
    } );
}

std::optional<custom_image> parse_custom_image( const std::string &value )
{
    const auto tokens = words( value );
    if( tokens.size() < 7 || tokens.size() > 9 ||
        !identifier( tokens[0] ) || !identifier( tokens[1] ) ||
        !identifier( tokens[2] ) || !identifier( tokens[3] ) ||
        ( tokens[4] != "true" && tokens[4] != "false" ) ||
        ( tokens[5] != "true" && tokens[5] != "false" ) ) {
        return std::nullopt;
    }
    const bool relative = tokens[5] == "true";
    const auto dimensions = static_cast<unsigned>( tokens.size() - 6 );
    if( relative && dimensions != 2 ) {
        return std::nullopt;
    }
    custom_image result{ tokens[0] == "none" ? "" : tokens[0], tokens[2],
                         { buffer_dimension{ 1, false }, { 1, false }, { 1, false } },
                         dimensions, tokens[4] == "true" };
    for( unsigned axis = 0; axis < dimensions; ++axis ) {
        const auto &token = tokens[6 + axis];
        if( relative ) {
            double scale = 0;
            const auto parsed = std::from_chars( token.data(), token.data() + token.size(), scale );
            if( parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() ||
                !std::isfinite( scale ) || scale <= 0 ) {
                return std::nullopt;
            }
            result.extent[axis] = { scale, true };
        } else {
            const auto extent = parse_dimension( token );
            if( !extent || extent->relative ) {
                return std::nullopt;
            }
            result.extent[axis] = *extent;
        }
    }
    std::transform( result.format.begin(), result.format.end(), result.format.begin(), []( unsigned char c ) {
        return std::tolower( c );
    } );
    return result;
}

std::optional<storage_buffer_property> parse_storage_buffer( const std::string &value )
{
    const auto tokens = words( value );
    if( tokens.size() != 1 && tokens.size() != 2 && tokens.size() != 4 ) {
        return std::nullopt;
    }
    unsigned bytes = 0;
    const auto &size = tokens.front();
    const auto parsed = std::from_chars( size.data(), size.data() + size.size(), bytes );
    if( parsed.ec != std::errc{} || parsed.ptr != size.data() + size.size() || !bytes ) {
        return std::nullopt;
    }
    storage_buffer_property result{ bytes, std::nullopt, {} };
    if( tokens.size() == 2 ) {
        result.initial_data = tokens[1];
    } else if( tokens.size() == 4 ) {
        if( tokens[1] != "true" ) {
            return std::nullopt;
        }
        auto &axes = result.scale.emplace();
        for( size_t i = 0; i < axes.size(); ++i ) {
            const auto &token = tokens[i + 2];
            const auto scale = std::from_chars( token.data(), token.data() + token.size(), axes[i] );
            if( scale.ec != std::errc{} || scale.ptr != token.data() + token.size() ||
                !std::isfinite( axes[i] ) || axes[i] <= 0 ) {
                return std::nullopt;
            }
        }
    }
    return result;
}

std::optional<graph_viewport> parse_viewport( const std::string &value )
{
    const auto tokens = words( value );
    if( tokens.empty() || tokens.size() > 3 ) {
        return std::nullopt;
    }
    graph_viewport viewport{ 1, 0, 0 };
    const std::array<float *, 3> fields{ &viewport.scale, &viewport.x, &viewport.y };
    for( size_t i = 0; i < tokens.size(); ++i ) {
        const auto &token = tokens[i];
        const char *start = token.data() + ( token.front() == '+' );
        const char *end = token.data() + token.size();
        const auto number = std::from_chars( start, end, *fields[i] );
        if( number.ec != std::errc{} || number.ptr != end || !std::isfinite( *fields[i] ) ) {
            return std::nullopt;
        }
    }
    return viewport;
}

class property_expression
{
    public:
        property_expression( std::string_view text, const property_macros &macros ) :
            rest_( text ), macros_( macros ) {}

        std::optional<bool> evaluate() {
            const auto value = logical_or();
            return valid_ && left_trim( rest_ ).empty() ? std::optional<bool>( value != 0 ) : std::nullopt;
        }

    private:
        std::string_view rest_;
        const property_macros &macros_;
        bool valid_ = true;
        unsigned depth_ = 0;

        bool take( std::string_view token ) {
            rest_ = left_trim( rest_ );
            if( rest_.substr( 0, token.size() ) != token ) {
                return false;
            }
            rest_.remove_prefix( token.size() );
            return true;
        }

        std::string_view name() {
            rest_ = left_trim( rest_ );
            constexpr std::string_view letters = "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
            if( rest_.empty() || letters.find( rest_.front() ) == letters.npos ) {
                return {};
            }
            const auto end = rest_.find_first_not_of(
                                 "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789" );
            const auto result = rest_.substr( 0, end );
            rest_.remove_prefix( result.size() );
            return result;
        }

        long long atom() {
            if( ++depth_ > 64 ) {
                valid_ = false;
                --depth_;
                return 0;
            }
            const auto value = unary();
            --depth_;
            return value;
        }

        long long unary() {
            if( take( "!" ) ) {
                return !atom();
            }
            if( take( "(" ) ) {
                const auto result = logical_or();
                if( !take( ")" ) ) {
                    valid_ = false;
                }
                return result;
            }
            const auto id = name();
            if( id == "true" || id == "false" ) {
                return id == "true";
            }
            if( id == "defined" ) {
                const bool brackets = take( "(" );
                const auto symbol = name();
                if( symbol.empty() || ( brackets && !take( ")" ) ) ) {
                    valid_ = false;
                }
                return macros_.count( std::string( symbol ) );
            }
            if( !id.empty() ) {
                const auto macro = macros_.find( std::string( id ) );
                if( macro == macros_.end() ) {
                    return 0;
                }
                auto text = left_trim( macro->second );
                if( text.empty() ) {
                    return 1;
                }
                // GLSL preprocessing emits unary signs as separate tokens.
                std::string normalized;
                if( text.front() == '-' || text.front() == '+' ) {
                    if( text.front() == '-' ) {
                        normalized = '-';
                    }
                    normalized += left_trim( text.substr( 1 ) );
                    text = normalized;
                }
                long long result = 0;
                const auto end = text.data() + text.size();
                const auto number = std::from_chars( text.data(), end, result );
                if( number.ec != std::errc{} ||
                    !left_trim( std::string_view( number.ptr, end - number.ptr ) ).empty() ) {
                    valid_ = false;
                }
                return result;
            }
            long long result = 0;
            if( rest_.empty() ) {
                valid_ = false;
                return result;
            }
            const auto number = std::from_chars( rest_.data(), rest_.data() + rest_.size(), result );
            if( number.ec != std::errc{} ) {
                valid_ = false;
                return 0;
            }
            rest_.remove_prefix( number.ptr - rest_.data() );
            return result;
        }

        long long comparison() {
            const auto left = atom();
            if( take( ">=" ) ) {
                return left >= atom();
            }
            if( take( "<=" ) ) {
                return left <= atom();
            }
            if( take( "==" ) ) {
                return left == atom();
            }
            if( take( "!=" ) ) {
                return left != atom();
            }
            if( take( ">" ) ) {
                return left > atom();
            }
            if( take( "<" ) ) {
                return left < atom();
            }
            return left;
        }

        long long logical_and() {
            auto value = comparison();
            while( take( "&&" ) ) {
                const auto right = comparison();
                value = value && right;
            }
            return value;
        }

        long long logical_or() {
            auto value = logical_and();
            while( take( "||" ) ) {
                const auto right = logical_and();
                value = value || right;
            }
            return value;
        }
};

std::optional<size_t> select_properties( std::vector<property_record> &records, property_macros macros )
{
    struct branch {
        bool parent;
        bool matched;
        bool else_seen;
    };
    std::vector<branch> scopes;
    bool active = true;
    for( auto &record : records ) {
        if( !record.directive ) {
            record.conditional = !active;
            continue;
        }
        const auto &key = record.key;
        auto value = std::string_view( record.value );
        value = value.substr( 0, value.find( "//" ) );
        const auto symbol = value.substr( 0, value.find_first_of( whitespace ) );
        if( key == "if" || key == "ifdef" || key == "ifndef" ) {
            std::optional<bool> condition = false;
            if( active ) {
                condition = key == "if" ? property_expression( value, macros ).evaluate() :
                            std::optional<bool>( ( macros.count( std::string( symbol ) ) != 0 ) ==
                                                 ( key == "ifdef" ) );
            }
            if( !condition || scopes.size() >= 64 ||
                ( key != "if" && ( symbol.empty() || !left_trim( value.substr( symbol.size() ) ).empty() ) ) ) {
                return record.line;
            }
            scopes.push_back( { active, *condition, false } );
            active = active && *condition;
        } else if( key == "else" || key == "elif" || key == "endif" ) {
            if( scopes.empty() ) {
                return record.line;
            }
            auto &scope = scopes.back();
            if( key == "endif" ) {
                active = scope.parent;
                scopes.pop_back();
                continue;
            }
            if( scope.else_seen ) {
                return record.line;
            }
            auto condition = std::optional<bool>( key == "else" );
            if( key == "elif" && scope.parent && !scope.matched ) {
                condition = property_expression( value, macros ).evaluate();
            }
            if( !condition ) {
                return record.line;
            }
            active = scope.parent && !scope.matched && *condition;
            scope.matched |= active;
            scope.else_seen = key == "else";
        } else if( active ) {
            if( key == "define" && !symbol.empty() && symbol.find( '(' ) == symbol.npos ) {
                macros[std::string( symbol )] = left_trim( value.substr( symbol.size() ) );
            } else if( key == "undef" && !symbol.empty() ) {
                macros.erase( std::string( symbol ) );
            } else {
                return record.line;
            }
        }
    }
    return scopes.empty() ? std::nullopt : std::optional<size_t>( records.back().line );
}
} // namespace

std::vector<property_record> parse_properties( std::string_view source )
{
    std::vector<property_record> records;
    std::istringstream input{ std::string( source ) };
    std::string logical;
    size_t conditional_depth = 0;
    size_t number = 0;
    size_t start = 0;
    bool continued = false;
    const auto append_property = [&]() {
        if( logical.empty() ) {
            return;
        }
        size_t split = 0;
        for( ; split < logical.size(); ++split ) {
            const char ch = logical[split];
            if( ch == '\\' && split + 1 < logical.size() ) {
                ++split;
            } else if( ch == '=' || ch == ':' || whitespace.find( ch ) != whitespace.npos ) {
                break;
            }
        }
        const std::string_view text( logical );
        auto value = left_trim( text.substr( split ) );
        if( !value.empty() && ( value.front() == '=' || value.front() == ':' ) ) {
            value = left_trim( value.substr( 1 ) );
        }
        records.push_back( { unescape( text.substr( 0, split ) ), unescape( value ), start, false,
                             conditional_depth != 0 } );
    };
    for( std::string line; std::getline( input, line ); ) {
        ++number;
        if( !line.empty() && line.back() == '\r' ) {
            line.pop_back();
        }
        if( !continued ) {
            start = number;
            logical.clear();
        }
        const auto content = left_trim( line );
        if( !content.empty() && ( content.front() == '#' || content.front() == '!' ) ) {
            if( content.front() == '#' ) {
                auto body = left_trim( content.substr( 1 ) );
                const auto command = body.substr( 0, body.find_first_of( whitespace ) );
                if( command == "if" || command == "ifdef" || command == "ifndef" ||
                    command == "elif" || command == "else" || command == "endif" ||
                    command == "define" || command == "undef" || command == "include" ) {
                    if( continued ) {
                        append_property();
                        logical.clear();
                        continued = false;
                    }
                    if( command == "if" || command == "ifdef" || command == "ifndef" ) {
                        ++conditional_depth;
                    }
                    records.push_back( { std::string( command ),
                                         std::string( left_trim( body.substr( command.size() ) ) ),
                                         number, true, conditional_depth != 0 } );
                }
                if( command == "endif" && conditional_depth ) {
                    --conditional_depth;
                }
            }
            if( !continued ) {
                continue;
            }
        }
        auto last = content.find_last_not_of( '\\' );
        const auto backslashes = last == content.npos ? content.size() : content.size() - last - 1;
        continued = backslashes % 2 != 0 && input.peek() != std::char_traits<char>::eof();
        logical += content.substr( 0, content.size() - ( continued ? 1 : 0 ) );
        if( !continued ) {
            append_property();
        }
    }
    return records;
}

pack_properties inspect_properties( const pack_text &pack, const property_macros *macros )
{
    pack_properties result;
    result.error = pack.error;
    if( !result.error.empty() ) {
        return result;
    }
    for( const auto &[file, source] : pack.files ) {
        const auto dot = file.rfind( '.' );
        if( dot == std::string::npos ) {
            continue;
        }
        const auto extension = std::string_view( file ).substr( dot );
        const bool language = file.compare( 0, 5, "lang/" ) == 0 && extension == ".lang";
        if( !language && extension != ".properties" ) {
            continue;
        }
        auto &document = result.documents.emplace( file, parse_properties( source ) ).first->second;
        auto selected = macros ? document : std::vector<property_record>{};
        if( macros ) {
            if( const auto line = select_properties( selected, *macros ) ) {
                result.error = file + ":" + std::to_string( *line ) + ": unsupported or invalid property directive";
                return result;
            }
        }
        const bool material = file == "block.properties" || file == "entity.properties" ||
                              file == "item.properties";
        for( const auto &record : macros ? selected : document ) {
            if( record.directive ) {
                continue;
            }
            if( macros && record.conditional ) {
                continue;
            }
            const auto &key = record.key;
            if( material ) {
                const auto separator = key.find( '.' );
                const auto type = key.substr( 0, separator );
                if( type == "block" || type == "entity" || type == "item" ) {
                    if( separator != key.npos ) {
                        int id = 0;
                        const auto end = key.data() + key.size();
                        const auto parsed = std::from_chars( key.data() + separator + 1, end, id );
                        if( parsed.ec == std::errc{} && parsed.ptr == end && id >= 0 ) {
                            result.materials[file].push_back(
                            { id, words( record.value ), record.line, record.conditional } );
                        }
                    }
                }
            }
            if( record.conditional ) {
                continue;
            }
            if( language ) {
                result.translations[file.substr( 5, dot - 5 )][key] = record.value;
            } else if( file == "dimension.properties" && key.compare( 0, 10, "dimension." ) == 0 ) {
                result.dimensions[key.substr( 10 )] = words( record.value );
            } else if( file == "shaders.properties" ) {
                constexpr std::string_view program_prefix = "program.";
                constexpr std::string_view enabled_suffix = ".enabled";
                const bool variable = key.compare( 0, 9, "variable." ) == 0;
                if( variable || key.compare( 0, 8, "uniform." ) == 0 ) {
                    const size_t first = variable ? 9 : 8;
                    const auto separator = key.find( '.', first );
                    if( separator == key.npos || separator == first || separator + 1 == key.size() ||
                        record.value.empty() ) {
                        result.error = file + ":" + std::to_string( record.line ) + ": invalid custom uniform " + key;
                        return result;
                    }
                    result.uniform_expressions.insert_or_assign( key.substr( separator + 1 ),
                    custom_uniform_expression{ key.substr( first, separator - first ),
                                               record.value, record.line, variable } );
                } else if( key == "texture.noise" ) {
                    result.noise_texture = record.value;
                } else if( key.compare( 0, 13, "bufferObject." ) == 0 ) {
                    unsigned index = 0;
                    const auto end = key.data() + key.size();
                    const auto parsed = std::from_chars( key.data() + 13, end, index );
                    auto buffer = parse_storage_buffer( record.value );
                    if( parsed.ec != std::errc{} || parsed.ptr != end || index > 8 || !buffer ) {
                        result.error = file + ":" + std::to_string( record.line ) + ": invalid SSBO declaration " + key;
                        return result;
                    }
                    result.storage_buffers.insert_or_assign( index, std::move( *buffer ) );
                } else if( key.compare( 0, 6, "image." ) == 0 ) {
                    const auto name = key.substr( 6 );
                    auto image = parse_custom_image( record.value );
                    if( !identifier( name ) || !image ) {
                        result.error = file + ":" + std::to_string( record.line ) + ": invalid custom image " + key;
                        return result;
                    }
                    result.custom_images.insert_or_assign( name, std::move( *image ) );
                } else if( key.compare( 0, 8, "texture." ) == 0 ||
                           key.compare( 0, 14, "customTexture." ) == 0 ) {
                    const bool global = key.compare( 0, 14, "customTexture." ) == 0;
                    const auto separator = global ? 13 : key.find( '.', 8 );
                    if( separator == key.npos || separator + 1 == key.size() ) {
                        continue;
                    }
                    const auto suffix = key.find( '.', separator + 1 );
                    const auto sampler = key.substr( separator + 1, suffix - separator - 1 );
                    auto parts = words( record.value );
                    if( !parts.empty() ) {
                        const std::string type = parts.size() > 1 && parts[1] == "TEXTURE_3D" ?
                                                 "sampler3D" : "sampler2D";
                        result.custom_textures[{ global ? "" : key.substr( 8, separator - 8 ),
                                                 sampler, type }] = std::move( parts );
                    }
                } else if( key.compare( 0, 6, "blend." ) == 0 ) {
                    result.blend_modes[key.substr( 6 )] = words( record.value );
                } else if( key.compare( 0, 5, "flip." ) == 0 ) {
                    const auto separator = key.rfind( '.' );
                    const auto buffer = color_buffer_name( std::string_view( key ).substr( separator + 1 ) );
                    if( separator <= 5 || buffer.empty() ||
                        ( record.value != "true" && record.value != "false" ) ) {
                        result.error = file + ":" + std::to_string( record.line ) +
                                       ": invalid buffer flip " + key;
                        return result;
                    }
                    result.buffer_flips[key.substr( 5, separator - 5 )][buffer] = record.value == "true";
                } else if( key.compare( 0, 6, "scale." ) == 0 ) {
                    const auto viewport = parse_viewport( record.value );
                    if( key.size() == 6 || !viewport ) {
                        result.error = file + ":" + std::to_string( record.line ) +
                                       ": invalid program viewport " + key;
                        return result;
                    }
                    result.viewports[key.substr( 6 )] = *viewport;
                } else if( key.compare( 0, 12, "size.buffer." ) == 0 ) {
                    const auto buffer = color_buffer_name( std::string_view( key ).substr( 12 ) );
                    const auto dimensions = words( record.value );
                    const auto width = dimensions.size() == 2 ? parse_dimension( dimensions[0] ) : std::nullopt;
                    const auto height = dimensions.size() == 2 ? parse_dimension( dimensions[1] ) : std::nullopt;
                    if( buffer.empty() || !width || !height ) {
                        result.error = file + ":" + std::to_string( record.line ) +
                                       ": invalid buffer size " + key;
                        return result;
                    }
                    result.buffer_sizes[buffer] = { *width, *height };
                } else if( key == "dhShadow.enabled" ) {
                    result.dh_shadows = record.value != "false";
                } else if( key == "shadow.culling" || key == "shadowCulling" ) {
                    result.shadow_bounds.mode = record.value == "reversed" ? shadow_culling::reversed :
                                                record.value == "false" ? shadow_culling::disabled :
                                                record.value == "true" ? shadow_culling::enabled :
                                                shadow_culling::automatic;
                } else if( key == "shadowEntities" ) {
                    result.shadow_draws.entities = record.value != "false";
                } else if( key == "shadowBlockEntities" ) {
                    result.shadow_draws.block_entities = record.value != "false";
                } else if( key == "shadowPlayer" ) {
                    result.shadow_draws.player = record.value != "false";
                } else if( macros && key.size() > program_prefix.size() + enabled_suffix.size() &&
                    key.compare( 0, program_prefix.size(), program_prefix ) == 0 &&
                    key.compare( key.size() - enabled_suffix.size(), enabled_suffix.size(), enabled_suffix ) == 0 ) {
                    const auto value = property_expression( record.value, *macros ).evaluate();
                    if( !value ) {
                        result.error = file + ":" + std::to_string( record.line ) +
                                       ": unsupported program condition for " + key;
                        return result;
                    }
                    const auto name = key.substr( program_prefix.size(),
                                                 key.size() - program_prefix.size() - enabled_suffix.size() );
                    result.program_enabled[name] = *value;
                } else if( key == "iris.features.required" || key == "iris.features.optional" ) {
                    auto &features = key == "iris.features.required" ? result.required_features :
                                     result.optional_features;
                    features = words( record.value );
                    for( auto &feature : features ) {
                        std::transform( feature.begin(), feature.end(), feature.begin(), []( unsigned char ch ) {
                            return static_cast<char>( std::toupper( ch ) );
                        } );
                    }
                } else if( key == "sliders" ) {
                    result.sliders = words( record.value );
                } else if( key.compare( 0, 8, "profile." ) == 0 ) {
                    result.profiles[key.substr( 8 )] = words( record.value );
                } else if( key.compare( 0, 7, "screen." ) == 0 && key.size() >= 14 &&
                            key.compare( key.size() - 8, 8, ".columns" ) == 0 ) {
                    const auto tokens = words( record.value );
                    if( tokens.size() == 1 ) {
                        const auto &number = tokens.front();
                        const auto end = number.data() + number.size();
                        int columns = 0;
                        const auto parsed = std::from_chars( number.data(), end, columns );
                        if( parsed.ec == std::errc{} && parsed.ptr == end && columns >= 1 && columns <= 8 ) {
                            result.screen_columns[key == "screen.columns" ? "" : key.substr( 7, key.size() - 15 )] =
                                columns;
                        }
                    }
                } else if( key == "screen" || key.compare( 0, 7, "screen." ) == 0 ) {
                    result.screens[key == "screen" ? "" : key.substr( 7 )] = words( record.value );
                }
            }
        }
    }
    return result;
}
static void adapt_photon_model_shadow_receivers( pack_text &pack )
{
    // Photon 1.4 packs a material mask into the opaque G-buffer. Mask 255 is
    // unused here. Restore its normal material before the lighting evaluation.
    // Apply the adapter only when all of the expected source anchors match.
    struct source_edit {
        const char *file;
        std::string_view anchor;
        std::string_view replacement;
        int count = 1;
    };
    constexpr const char *solid = "program/gbuffers_all_solid.fsh";
    constexpr const char *deferred = "program/d4_deferred_shading.fsh";
    constexpr const char *pcss = "include/lighting/shadows/pcss.glsl";
    constexpr source_edit edits[] = {
        { solid, "uniform int entityId;",
          "uniform int entityId;\nuniform int cata_iris_avatar;\nuniform int cata_iris_vehicle;" },
        { solid, "    gbuffer_data_0.z = pack_unorm_2x8(encode_unit_vector(flat_normal));",
          "#if defined PROGRAM_GBUFFERS_ENTITIES\n"
          "    if ((cata_iris_avatar != 0 || cata_iris_vehicle != 0) && material_mask == 0u) {\n"
          "        gbuffer_data_0.y = pack_unorm_2x8(base_color.b, 1.0);\n"
          "    }\n"
          "#endif\n"
          "    gbuffer_data_0.z = pack_unorm_2x8(encode_unit_vector(flat_normal));" },
        { deferred, "uint material_mask = uint(255.0 * data[1].y);",
          "bool avatar_receiver = data[1].y == 1.0;\n"
          "        uint material_mask = avatar_receiver ? 0u : uint(255.0 * data[1].y);" },
        { deferred, "shadow_near = get_filtered_shadows(\n",
          "shadow_near = get_filtered_shadows(\n                avatar_receiver,\n" },
        { "program/gbuffers_all_translucent.fsh", "vec3 shadows = get_filtered_shadows(\n",
          "vec3 shadows = get_filtered_shadows(\n        false,\n" },
        { pcss, "vec3 get_filtered_shadows(\n", "vec3 get_filtered_shadows(\n    bool avatar_receiver,\n" },
        { pcss, "edge_factor -= edge_factor * skylight;",
          "edge_factor -= edge_factor * skylight;\n"
          "    if (avatar_receiver) {\n"
          "        edge_factor = vec3(0.0);\n"
          "        bias *= min(1.0, 0.012 / max(length(bias), 1e-5));\n"
          "    }" },
        { pcss, "#ifdef PIXELATED_SHADOWS\n",
          "#ifdef PIXELATED_SHADOWS\n    if (!avatar_receiver) {\n" },
        { pcss, "    scene_pos = scene_pos - cameraPosition;\n#endif",
          "    scene_pos = scene_pos - cameraPosition;\n    }\n#endif" },
    };
    const auto apply_group = [&]( const auto &group ) {
        for( const auto &edit : group ) {
            const auto source = pack.files.find( edit.file );
            if( source == pack.files.end() ) {
                return false;
            }
            size_t after = 0;
            for( int i = 0; i < edit.count; ++i ) {
                const auto offset = source->second.find( edit.anchor, after );
                if( offset == std::string::npos ) {
                    return false;
                }
                after = offset + edit.anchor.size();
            }
            if( source->second.find( edit.anchor, after ) != std::string::npos ) {
                return false;
            }
        }
        for( const auto &edit : group ) {
            auto &source = pack.files.at( edit.file );
            size_t after = 0;
            for( int i = 0; i < edit.count; ++i ) {
                const auto offset = source.find( edit.anchor, after );
                source.replace( offset, edit.anchor.size(), edit.replacement );
                after = offset + edit.replacement.size();
            }
        }
        return true;
    };
    if( !apply_group( edits ) ) {
        return;
    }

    // PCSS samples are offset in undistorted orthographic clip space. Project
    // the receiver plane into that space for both the blocker search and the
    // filter. Otherwise the nearest edge of a sloping card occludes the rest
    // of the same card as the shadow texel grid moves across it. Leave terrain,
    // translucent materials and unrecognised pack layouts on their own path.
    constexpr source_edit plane_edits[] = {
        { pcss, "vec2 blocker_search(vec3 scene_pos,",
          R"(// Undo the radial distortion at an actual texel centre. The comparison
// depth is linear on the original plane, not on the distorted shadow map.
vec2 cata_plane_offset(vec2 uv, vec2 center) {
    vec2 p = 2.0 * uv - 1.0;
    float inv = (1.0 - SHADOW_DISTORTION) / max(1e-4, 1.0 - SHADOW_DISTORTION * quartic_length(p));
    return p * inv - center;
}

float cata_plane_shadow(vec2 uv, float z, vec2 center, vec2 offset, vec3 slope) {
    if (slope.z == 0.0) {
        return texture(shadowtex1, vec3(uv, z + dot(slope.xy, offset)));
    }
    // At grazing angles or far from the camera the four neighbours need
    // different reference depths. Preserve the sampler's bilinear weights.
    vec2 grid = uv * float(shadow_map_res) - 0.5;
    vec2 f = fract(grid);
    float visibility = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 corner = vec2(i & 1, i >> 1);
        vec2 sample_uv = (floor(grid) + corner + 0.5) * shadow_map_pixel_size;
        float ref = z + dot(slope.xy, cata_plane_offset(sample_uv, center));
        vec2 w = mix(1.0 - f, f, corner);
        visibility += w.x * w.y * texture(shadowtex1, vec3(sample_uv, ref));
    }
    return visibility;
}

vec2 blocker_search(vec3 receiver_slope, vec3 scene_pos,)" },
        { pcss, "float weight = step(depth, ref_z);",
          R"(vec2 tap = receiver_slope.z == 0.0 ? offset : cata_plane_offset(
            (floor(uv * float(shadow_map_res)) + 0.5) * shadow_map_pixel_size, shadow_clip_pos.xy);
        float weight = step(depth, ref_z + dot(receiver_slope.xy, tap));)" },
        { pcss, "vec3 shadow_pcf(\n", "vec3 shadow_pcf(\n    vec3 receiver_slope,\n" },
        { pcss, "texture(shadowtex1, vec3(uv, shadow_screen_pos.z))",
          "cata_plane_shadow(uv, shadow_screen_pos.z, shadow_clip_pos.xy, offset, receiver_slope)", 2 },
        { pcss, "step(depth, shadow_screen_pos_translucent.z)",
          R"(step(depth, shadow_screen_pos_translucent.z + dot(receiver_slope.xy,
                receiver_slope.z == 0.0 ? offset : cata_plane_offset(
                    (vec2(texel) + 0.5) * shadow_map_pixel_size, shadow_clip_pos_translucent.xy))))" },
        { pcss, "    if (avatar_receiver) {\n        edge_factor = vec3(0.0);\n"
          "        bias *= min(1.0, 0.012 / max(length(bias), 1e-5));\n    }",
          R"(    vec3 receiver_slope = vec3(0.0);
    if (avatar_receiver) {
        edge_factor = vec3(0.0);
        vec3 n = mat3(shadowModelView) * flat_normal;
        vec2 proj = vec2(shadowProjection[0].x, shadowProjection[1].y);
        float nz = (n.z < 0.0 ? -1.0 : 1.0) * max(abs(n.z), 0.05);
        receiver_slope.xy = -0.5 * SHADOW_DEPTH_SCALE * shadowProjection[2].z * n.xy / (proj * nz);
        // Cover the remaining bilinear footprint after shadow-map distortion.
        vec2 center = project_ortho(shadowProjection, transform(shadowModelView, scene_pos)).xy;
        float d = get_distortion_factor(center);
        float texel = 2.0 * shadow_map_pixel_size * d * d / ((1.0 - SHADOW_DISTORTION) * abs(proj.x));
        float footprint = 0.003 + 1.45 * texel * length(n.xy);
        float limit = 0.006 + 0.07 * abs(n.z);
        receiver_slope.z = footprint > limit ? 1.0 : 0.0;
        bias = flat_normal * min(footprint, limit);
    })" },
        { pcss, "blocker_search(scene_pos, dither,",
          "blocker_search(receiver_slope, avatar_receiver ? scene_pos + bias : scene_pos, dither," },
        { pcss, "vec3 shadow = shadow_pcf(\n", "vec3 shadow = shadow_pcf(\n        receiver_slope,\n" }
    };
    apply_group( plane_edits );

    // Photon uses its basic program for lines and assumes a constant up
    // normal. Our untextured vehicle paint also goes through this program.
    // The vehicle mesh has already applied yaw, grade and inverse cab scale.
    // Orient double-sided sheets towards the eye without changing the
    // world-space basis used by the deferred pass. Mask 255 selects the
    // same non-voxel shadow receiver as other moving meshes, without MToon.
    constexpr const char *basic_vertex = "program/gbuffers_basic.vsh";
    constexpr const char *basic_pixel = "program/gbuffers_basic.fsh";
    constexpr source_edit vehicle_edits[] = {
        { basic_vertex, "flat out vec4 tint;",
          "flat out vec4 tint;\nout vec3 cata_vehicle_normal;" },
        { basic_vertex, "    vec3 view_pos = transform(gl_ModelViewMatrix, gl_Vertex.xyz);",
          R"(    vec3 view_pos = transform(gl_ModelViewMatrix, gl_Vertex.xyz);
    vec3 body_normal = gl_Normal;
    cata_vehicle_normal = dot(mat3(gl_ModelViewMatrix) * body_normal, view_pos) > 0.0
        ? -body_normal : body_normal;)" },
        { basic_vertex, "    tint = vaColor;",
          "#if defined PROGRAM_GBUFFERS_LINE\n    cata_vehicle_normal = vec3(0.0, 1.0, 0.0);\n#endif\n    tint = vaColor;" },
        { basic_pixel, "flat in vec4 tint;",
          "flat in vec4 tint;\nin vec3 cata_vehicle_normal;" },
        { basic_pixel, "const vec3 normal = vec3(0.0, 1.0, 0.0);",
          "uniform int cata_iris_vehicle;" },
        { basic_pixel, "    vec2 encoded_normal = encode_unit_vector(normal);",
          R"(    vec3 normal = vec3(0.0, 1.0, 0.0);
    if (cata_iris_vehicle != 0 && dot(cata_vehicle_normal, cata_vehicle_normal) > 1e-8) {
        normal = normalize(cata_vehicle_normal);
    }
    vec2 encoded_normal = encode_unit_vector(normal);)" },
        { basic_pixel, "    gbuffer_data_0.y = pack_unorm_2x8(base_color.b, 0.0);",
          "    gbuffer_data_0.y = pack_unorm_2x8(base_color.b, cata_iris_vehicle != 0 ? 1.0 : 0.0);" },
    };
    apply_group( vehicle_edits );

    // Photon normally applies its terrain BRDF to all entity pixels. Store
    // MToon's painted color in the same G-buffer and reserve mask 254 for it.
    // If the pack has a different layout, retain the shadow adapter above.
    constexpr const char *vertex = "program/gbuffers_all_solid.vsh";
    constexpr source_edit toon_edits[] = {
        { vertex, "flat out mat3 tbn;", R"(flat out mat3 tbn;
#if defined PROGRAM_GBUFFERS_ENTITIES
out vec3 cata_toon_normal;
#endif)" },
        { vertex, "    tbn = get_tbn_matrix();", R"(    tbn = get_tbn_matrix();
#if defined PROGRAM_GBUFFERS_ENTITIES
    cata_toon_normal = tbn[2];
#endif)" },
        { solid, "uniform int cata_iris_avatar;", R"(uniform int cata_iris_avatar;
uniform vec4 cata_iris_toon;
uniform vec4 cata_iris_toon_shade;
uniform vec4 cata_iris_toon_rim;
in vec3 cata_toon_normal;)" },
        { solid, "        gbuffer_data_0.y = pack_unorm_2x8(base_color.b, 1.0);",
          R"(        if (cata_iris_toon.x > 0.0) {
            vec3 n = normalize(cata_toon_normal);
            vec3 eye = normalize(gbufferModelViewInverse[3].xyz - scene_pos);
            float feather = cata_iris_toon.y;
            float shade = clamp01(0.5 + 0.5 * (dot(n, light_dir) + cata_iris_toon_shade.a) / feather);
            vec3 paint = pow(max(base_color.rgb, vec3(0.0)), vec3(2.2));
            vec3 dark = cata_iris_toon_shade.rgb * mix(vec3(1.0), paint, cata_iris_toon.w);
            float rim = pow(clamp01(1.0 - dot(n, eye) + cata_iris_toon.z), max(0.0001, cata_iris_toon_rim.a));
            paint = mix(dark, paint, 0.4 + 0.6 * shade) + cata_iris_toon_rim.rgb * rim;
            vec3 ink = pow(clamp01(paint), vec3(1.0 / 2.2));
            gbuffer_data_0.x = pack_unorm_2x8(ink.rg);
            gbuffer_data_0.y = pack_unorm_2x8(ink.b, 254.0 / 255.0);
        } else {
            gbuffer_data_0.y = pack_unorm_2x8(base_color.b, 1.0);
        })" },
        { deferred, "bool avatar_receiver = data[1].y == 1.0;",
          R"(bool toon_receiver = round(data[1].y * 255.0) == 254.0;
        bool avatar_receiver = toon_receiver || data[1].y == 1.0;)" },
        { deferred, "        fragment_color = get_diffuse_lighting(",
          R"(        if (toon_receiver) material.albedo = vec3(1.0);
        fragment_color = get_diffuse_lighting()" },
        { deferred, "        // Specular highlight",
          R"(        if (toon_receiver) {
            // Keep the pack's filtered shadows, sky and local light. Limit the
            // illuminant's chroma and highlights, not the painted palette.
            float energy = dot(fragment_color, vec3(0.2627, 0.6780, 0.0593));
            vec3 light = mix(vec3(energy), fragment_color, 0.25);
            fragment_color = srgb_eotf_inv(albedo) * (light / (1.0 + 0.55 * energy));
        } else {
        // Specular highlight)" },
        { deferred, "        // Apply fog", "        }\n        // Apply fog" },
    };
    apply_group( toon_edits );
}

std::string resolve_pack_dimension( const pack_properties &properties, std::string &error )
{
    std::string cdda;
    std::string overworld;
    std::string wildcard;
    for( const auto &[folder, dimensions] : properties.dimensions ) {
        if( folder.empty() || folder == "." || folder == ".." ||
            folder.find_first_of( "/\\:" ) != std::string::npos ) {
            error = "Invalid Iris dimension folder: " + folder;
            return {};
        }
        for( const auto &dimension : dimensions ) {
            auto *selected = dimension == "cdda:overworld" ? &cdda :
                             dimension == "overworld" || dimension == "minecraft:overworld" ||
                             dimension == "the_overworld" || dimension == "minecraft:the_overworld" ?
                             &overworld : dimension == "*" ? &wildcard : nullptr;
            if( selected ) {
                if( !selected->empty() && *selected != folder ) {
                    error = "Conflicting Iris dimension mapping: " + dimension;
                    return {};
                }
                *selected = folder;
            }
        }
    }
    // This is a CDDA pack target, not a change of the simulated world.
    return !cdda.empty() ? cdda : !overworld.empty() ? overworld : wildcard;
}

pack_source prepare_pack_source( const std::filesystem::path &path )
{
    pack_source result;
    result.path = path;
    result.inventory = inspect_pack( path );
    result.text = load_pack_text( path, result.inventory );
    if( !result.text.error.empty() ) {
        result.error = result.text.error;
        return result;
    }
    result.properties = inspect_properties( result.text );
    if( !result.properties.error.empty() ) {
        result.error = result.properties.error;
        return result;
    }
    if( result.text.files.count( "dimension.properties" ) ) {
        result.program_directory = resolve_pack_dimension( result.properties, result.error );
        if( !result.error.empty() ) {
            return result;
        }
    } else {
        for( const auto &file : result.inventory.files ) {
            const std::string_view name( file );
            const auto folder = name.substr( 0, name.find( '/' ) );
            if( folder.substr( 0, 5 ) == "world" && folder.size() > 5 && folder.size() < name.size() ) {
                const auto suffix = folder.substr( folder[5] == '-' ? 6 : 5 );
                if( !suffix.empty() && suffix.find_first_not_of( "0123456789" ) == suffix.npos ) {
                    result.program_directory = "world0";
                    break;
                }
            }
        }
    }
    for( const auto &entry : result.inventory.programs ) {
        const auto &program = entry.first;
        const auto slash = program.rfind( '/' );
        const auto directory = slash == program.npos ? std::string{} : program.substr( 0, slash );
        if( directory == result.program_directory ) {
            result.programs.push_back( program );
        }
    }
    if( result.programs.empty() ) {
        result.error = "No Iris programs for the Overworld";
    } else {
        if( !std::getenv( "CDDA_FP3D_PLAYER_QA_STOCK_RECEIVER" ) ) {
            adapt_photon_model_shadow_receivers( result.text );
        }
        result.settings = inspect_shader_settings( result.text, result.properties );
    }
    return result;
}
pack_compilation prepare_pack_compilation( const pack_source &pack, const property_macros &options )
{
    pack_compilation result;
    if( !pack.error.empty() ) {
        result.error = pack.error;
        return result;
    }
    result.properties = inspect_properties( pack.text, &options );
    if( !result.properties.error.empty() ) {
        result.error = result.properties.error;
        return result;
    }
    for( const auto &path : pack.programs ) {
        const auto slash = path.rfind( '/' );
        const auto name = slash == path.npos ? path : path.substr( slash + 1 );
        if( name == "dh_shadow" && !result.properties.dh_shadows ) {
            continue;
        }
        auto profile_override = pack.effective_options.programs.find( path );
        if( profile_override == pack.effective_options.programs.end() ) {
            profile_override = pack.effective_options.programs.find( name );
        }
        if( profile_override != pack.effective_options.programs.end() && !profile_override->second ) {
            continue;
        }
        auto condition = result.properties.program_enabled.find( path );
        if( condition == result.properties.program_enabled.end() ) {
            condition = result.properties.program_enabled.find( name );
        }
        if( condition != result.properties.program_enabled.end() && !condition->second ) {
            continue;
        }
        const auto program = pack.inventory.programs.find( path );
        if( program == pack.inventory.programs.end() ) {
            result.error = "Missing Iris program inventory entry: " + path;
            return result;
        }
        program_source_job job{ name, program->second, {} };
        const bool vertex = job.stages.count( shader_stage::vertex );
        const bool fragment = job.stages.count( shader_stage::fragment );
        if( job.stages.count( shader_stage::geometry ) ) {
            job.error = "SDL GPU does not expose the Iris geometry shader stage: " + path;
        } else if( job.stages.count( shader_stage::tess_control ) ||
                   job.stages.count( shader_stage::tess_evaluation ) ) {
            job.error = "SDL GPU does not expose the Iris tessellation shader stages: " + path;
        } else if( vertex != fragment ) {
            job.error = "Missing graphics stage in Iris program: " + path;
        }
        result.programs.push_back( std::move( job ) );
    }
    return result;
}

distant_horizons_programs inspect_distant_horizons( const pack_source &pack,
        property_macros options )
{
    distant_horizons_programs result;
    options.insert_or_assign( "DISTANT_HORIZONS", "1" );
    const auto plan = prepare_pack_compilation( pack, options );
    if( !plan.error.empty() ) {
        result.invalid = true;
        return result;
    }
    for( const auto &job : plan.programs ) {
        bool *available = job.name == "dh_terrain" ? &result.terrain :
                          job.name == "dh_water" ? &result.water :
                          job.name == "dh_shadow" ? &result.shadow : nullptr;
        if( available ) {
            *available = job.error.empty() && job.stages.size() == 2 &&
                         job.stages.count( shader_stage::vertex ) && job.stages.count( shader_stage::fragment );
            result.invalid |= !*available;
        }
    }
    result.macro = std::any_of( pack.text.files.begin(), pack.text.files.end(), []( const auto &file ) {
        return file.second.find( "DISTANT_HORIZONS" ) != std::string::npos;
    } );
    return result;
}
} // namespace fp3d_iris
#endif
