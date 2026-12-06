#include "fp3d_vrm_catalog.h"

#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "fp3d_mmd_model.h"
#include "fp3d_vrm_cache.h"
#include "fp3d_vrm_file.h"
#include "fp3d_vrm_glb.h"
#include "json.h"
#include "json_loader.h"
#include "options.h"
#include "path_info.h"

namespace fp3d_vrm
{
namespace
{
namespace fs = std::filesystem;

constexpr std::size_t thumbnail_limit = 4 * 1024 * 1024;
constexpr std::size_t catalog_limit = 512;
constexpr std::size_t traversal_limit = 8192;
constexpr int directory_depth_limit = 16;

using file_io::is_reparse_point;

std::optional<thumbnail_range> embedded_thumbnail( const file_io::read_file &file, const JsonObject &root,
        const int image_index, const std::size_t bin_header )
{
    if( image_index < 0 || file.size() - bin_header < 8 || !root.has_array( "images" ) ||
        !root.has_array( "bufferViews" ) ) {
        return std::nullopt;
    }
    const JsonArray images = root.get_array( "images" );
    if( static_cast<std::size_t>( image_index ) >= images.size() ) {
        return std::nullopt;
    }
    const JsonObject image = images.get_object( image_index );
    image.allow_omitted_members();
    const auto mime = image.get_string( "mimeType", "" );
    const auto view_index = image.get_int( "bufferView", -1 );
    const JsonArray views = root.get_array( "bufferViews" );
    if( image.has_member( "uri" ) || ( mime != "image/png" && mime != "image/jpeg" ) ||
        view_index < 0 || static_cast<std::size_t>( view_index ) >= views.size() ) {
        return std::nullopt;
    }
    const JsonObject view = views.get_object( view_index );
    view.allow_omitted_members();
    const int offset = view.get_int( "byteOffset", 0 );
    const int length = view.get_int( "byteLength", 0 );
    const auto bin = file.read( bin_header, 8 );
    const auto bin_size = glb::read_u32( bin, 0 );
    if( view.get_int( "buffer", -1 ) != 0 || glb::read_u32( bin, 4 ) != glb::bin_chunk ||
        bin_size > file.size() - bin_header - 8 || offset < 0 || length <= 0 ||
        static_cast<std::size_t>( length ) > thumbnail_limit ||
        static_cast<std::size_t>( offset ) > bin_size ||
        static_cast<std::size_t>( length ) > bin_size - offset ) {
        return std::nullopt;
    }
    return thumbnail_range{ bin_header + 8 + static_cast<std::size_t>( offset ),
                            static_cast<std::size_t>( length ) };
}

void read_metadata( const file_io::read_file &file, catalog_entry &entry )
{
    const auto header = file.read( 0, glb::json_offset );
    const auto json_size = glb::checked_json_size( header, file.size() );
    auto json = file.read( glb::json_offset, json_size );
    glb::check_json_depth( json );
    const JsonObject root = json_loader::from_string( std::move( json ) ).get_object();
    root.allow_omitted_members();
    if( !root.has_object( "extensions" ) ) {
        throw std::runtime_error( "GLB has no VRM extension" );
    }
    const JsonObject extensions = root.get_object( "extensions" );
    extensions.allow_omitted_members();
    int image_index = -1;
    if( extensions.has_object( "VRMC_vrm" ) ) {
        const JsonObject vrm = extensions.get_object( "VRMC_vrm" );
        vrm.allow_omitted_members();
        if( vrm.get_string( "specVersion", "" ) != "1.0" ) {
            throw std::runtime_error( "Unknown VRM 1.x specification version" );
        }
        const JsonObject meta = vrm.get_object( "meta" );
        meta.allow_omitted_members();
        entry.format = format_version::vrm1;
        entry.name = meta.get_string( "name", entry.name );
        entry.version = meta.get_string( "version", "" );
        if( meta.has_array( "authors" ) ) {
            const JsonArray authors = meta.get_array( "authors" );
            for( std::size_t i = 0; i < std::min<std::size_t>( authors.size(), 32 ); ++i ) {
                entry.authors.push_back( authors.get_string( i ).substr( 0, 1024 ) );
            }
        }
        entry.humanoid = vrm.has_object( "humanoid" );
        entry.expressions = vrm.has_object( "expressions" );
        entry.look_at = vrm.has_object( "lookAt" );
        entry.spring_bones = extensions.has_object( "VRMC_springBone" );
        image_index = meta.get_int( "thumbnailImage", -1 );
    } else if( extensions.has_object( "VRM" ) ) {
        const JsonObject vrm = extensions.get_object( "VRM" );
        vrm.allow_omitted_members();
        if( vrm.get_string( "specVersion", "" ).compare( 0, 2, "0." ) != 0 ) {
            throw std::runtime_error( "Unknown VRM 0.x specification version" );
        }
        const JsonObject meta = vrm.get_object( "meta" );
        meta.allow_omitted_members();
        entry.format = format_version::vrm0;
        entry.name = meta.get_string( "title", entry.name );
        entry.version = meta.get_string( "version", "" );
        if( meta.has_string( "author" ) ) {
            entry.authors.push_back( meta.get_string( "author" ).substr( 0, 1024 ) );
        }
        entry.humanoid = vrm.has_object( "humanoid" );
        entry.expressions = vrm.has_object( "blendShapeMaster" );
        entry.look_at = vrm.has_object( "firstPerson" );
        entry.spring_bones = vrm.has_object( "secondaryAnimation" );
        const int texture = meta.get_int( "texture", -1 );
        if( texture >= 0 && root.has_array( "textures" ) ) {
            const JsonArray textures = root.get_array( "textures" );
            if( static_cast<std::size_t>( texture ) < textures.size() ) {
                const JsonObject selected = textures.get_object( texture );
                selected.allow_omitted_members();
                image_index = selected.get_int( "source", -1 );
            }
        }
    } else {
        throw std::runtime_error( "GLB has no VRM extension" );
    }
    if( entry.name.size() > 1024 || entry.version.size() > 1024 ) {
        throw std::runtime_error( "VRM model name or version exceeds the metadata limit" );
    }
    entry.thumbnail = embedded_thumbnail( file, root, image_index, glb::json_offset + json_size );
    if( !entry.humanoid ) {
        entry.error = "VRM is missing humanoid metadata";
    }
}

std::wstring model_extension( const fs::path &path )
{
    auto extension = path.extension().native();
    for( auto &character : extension ) {
        if( character >= L'A' && character <= L'Z' ) {
            character += L'a' - L'A';
        }
    }
    return extension;
}

fs::path expected_root( const fs::path &directory, std::error_code &error )
{
    const auto absolute = fs::absolute( directory, error );
    if( error ) {
        return {};
    }
    const auto parent = fs::canonical( absolute.parent_path(), error );
    return error ? fs::path{} : parent / absolute.filename();
}

fs::path verified_root( const fs::path &directory )
{
    std::error_code error;
    auto root = expected_root( directory, error );
    if( error || is_reparse_point( root ) || !fs::is_directory( root, error ) ) {
        throw std::runtime_error( "Could not verify the playermodels directory" );
    }
    return root;
}

fs::path model_directory()
{
    const char *base = SDL_GetBasePath();
    return base && *base ? fs::u8path( base ) / "playermodels" : fs::path{};
}
} // namespace

model_catalog::model_catalog( fs::path directory, fs::path cache ) : directory_( std::move( directory ) ),
    cache_( std::move( cache ) )
{
}

bool model_catalog::ensure_directory()
{
    error_.clear();
    std::error_code ec;
    if( directory_.empty() ) {
        error_ = "Could not locate the game directory";
        return false;
    }
    const auto root = expected_root( directory_, ec );
    if( !ec ) {
        fs::create_directory( root, ec );
    }
    if( ec || is_reparse_point( root ) || !fs::is_directory( root, ec ) ) {
        error_ = "playermodels must be a readable directory in the game folder";
        return false;
    }
    return true;
}

bool model_catalog::refresh()
{
    if( !ensure_directory() ) {
        entries_.clear();
        return false;
    }
    std::error_code ec;
    const fs::path root = expected_root( directory_, ec );
    if( ec || is_reparse_point( root ) ) {
        error_ = "Could not resolve the playermodels directory";
        entries_.clear();
        return false;
    }

    const std::string directory_id = root.generic_u8string();
    bool changed = false;
    if( !index_restored_ ) {
        index_restored_ = true;
        if( auto restored = read_cached_index( cache_, directory_id ) ) {
            entries_ = std::move( *restored );
        } else {
            changed = true;
        }
    }

    const fs::recursive_directory_iterator end;
    fs::recursive_directory_iterator files( root, fs::directory_options::skip_permission_denied, ec );
    index next;
    std::size_t visited = 0;
    for( ; !ec && files != end && visited < traversal_limit && next.size() < catalog_limit;
         files.increment( ec ), ++visited ) {
        const auto &path = files->path();
        if( is_reparse_point( path ) ) {
            files.disable_recursion_pending();
            continue;
        }
        if( files.depth() >= directory_depth_limit ) {
            files.disable_recursion_pending();
        }
        std::error_code status_error;
        const auto extension = model_extension( path );
        const bool pmx = extension == L".pmx";
        if( ( !pmx && extension != L".vrm" ) || !files->is_regular_file( status_error ) ) {
            continue;
        }
        const auto relative = path.lexically_relative( root );
        std::string id = relative.generic_u8string();
        catalog_entry entry;
        entry.name = path.stem().u8string();
        try {
            const file_io::read_file source( root / relative, pmx ? 17 : glb::json_offset,
                                             pmx ? fp3d_mmd::pmx_file_limit : glb::file_limit );
            entry.file_signature = source.signature;
            const auto previous = entries_.find( id );
            if( previous != entries_.end() && previous->second.file_signature == entry.file_signature ) {
                entry = previous->second;
            } else {
                changed = true;
                if( pmx ) {
                    const auto metadata = fp3d_mmd::probe( source.read( 0,
                                          std::min( source.size(), fp3d_mmd::pmx_metadata_limit ) ) );
                    entry.format = metadata.pmx21 ? format_version::pmx21 : format_version::pmx20;
                    if( !metadata.name.empty() ) {
                        entry.name = metadata.name;
                    }
                } else {
                    read_metadata( source, entry );
                }
            }
        } catch( const JsonError & ) {
            entry.error = "Invalid VRM metadata JSON";
        } catch( const std::runtime_error &error ) {
            changed = true;
            entry.error = error.what();
        }
        next.emplace( std::move( id ), std::move( entry ) );
    }
    changed |= entries_.size() != next.size();
    entries_.swap( next );
    if( ec || files != end ) {
        error_ = ec ? "Could not scan the entire playermodels directory" :
                 "The playermodels directory exceeds the scan limit";
        return false;
    }
    if( changed ) {
        write_cached_index( cache_, directory_id, entries_ );
    }
    return true;
}

const model_catalog::index &model_catalog::entries() const
{
    return entries_;
}

const std::string &model_catalog::error() const
{
    return error_;
}

file_io::read_file model_catalog::open_indexed_model( const std::string_view id ) const
{
    const auto entry = entries_.find( id );
    if( entry == entries_.end() || !entry->second.error.empty() ) {
        throw std::runtime_error( "VRM model is no longer available in the catalog" );
    }
    const bool pmx = entry->second.format == format_version::pmx20 ||
                     entry->second.format == format_version::pmx21;
    file_io::read_file source( verified_root( directory_ ) / fs::u8path( entry->first ),
                              pmx ? 17 : glb::json_offset,
                              pmx ? fp3d_mmd::pmx_file_limit : glb::file_limit );
    if( source.signature != entry->second.file_signature ) {
        throw std::runtime_error( "Player model changed since refresh" );
    }
    return source;
}

std::string model_catalog::read_model( const std::string_view id ) const
{
    const auto source = open_indexed_model( id );
    return source.read( 0, source.size() );
}

void model_catalog::verify_model( const std::string_view id ) const
{
    static_cast<void>( open_indexed_model( id ) );
}

std::string model_catalog::read_companion_file( const std::string_view id,
        const std::string_view relative, const std::size_t encoded_limit ) const
{
    const auto entry = entries_.find( id );
    if( entry == entries_.end() || !entry->second.error.empty() ) {
        throw std::runtime_error( "Player model is no longer available in the catalog" );
    }
    if( relative.empty() || relative.size() > 1024 ||
        relative.find_first_of( ":*?\"<>|" ) != std::string_view::npos ||
        std::any_of( relative.begin(), relative.end(), []( unsigned char c ) { return c < 0x20; } ) ) {
        throw std::runtime_error( "Invalid player model companion path" );
    }
    const auto texture = fs::u8path( relative );
    if( texture.has_root_path() || !texture.has_filename() ) {
        throw std::runtime_error( "Player model companion files must stay in their model folder" );
    }
    auto path = ( verified_root( directory_ ) / fs::u8path( entry->first ) ).parent_path();
    for( const auto &segment : texture ) {
        if( segment == L"." ) {
            continue;
        }
        const auto &name = segment.native();
        if( name.empty() || name.back() == L'.' || name.back() == L' ' ) {
            throw std::runtime_error( "Player model companion files must stay in their model folder" );
        }
        path /= segment;
        if( is_reparse_point( path ) ) {
            throw std::runtime_error( "Player model companion path cannot pass through a reparse point" );
        }
    }
    const file_io::read_file source( path, 4, encoded_limit );
    return source.read( 0, source.size() );
}

std::optional<std::string> model_catalog::read_thumbnail( const std::string_view id ) const
{
    const auto entry = entries_.find( id );
    if( entry == entries_.end() || !entry->second.thumbnail ) {
        return std::nullopt;
    }
    const auto source = open_indexed_model( id );
    return load_cached_thumbnail( cache_, source, *entry->second.thumbnail );
}

model_catalog &game_catalog()
{
    static model_catalog catalog( model_directory(), game_cache_directory() );
    return catalog;
}

std::filesystem::path game_model_directory()
{
    return model_directory();
}

std::string default_game_model_selection()
{
    constexpr const char *selection = "DeepSeek/DeepSeek.vrm";
    const auto directory = game_model_directory();
    std::error_code error;
    return !directory.empty() && fs::is_regular_file( directory / selection, error ) ?
           selection : "";
}

std::filesystem::path game_cache_directory()
{
    return fs::u8path( PATH_INFO::user_dir() ) / "cache" / "playermodels";
}

std::filesystem::path enabled_game_cache_directory()
{
    return get_option<bool>( "FP3D_PLAYER_DISK_CACHE" ) ? game_cache_directory() : fs::path{};
}

std::uint64_t game_cache_limit()
{
    return static_cast<std::uint64_t>( get_option<int>( "FP3D_PLAYER_CACHE_LIMIT" ) ) * cache_mib;
}

} // namespace fp3d_vrm
