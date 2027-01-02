#include "fp3d_room_mods.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "fp3d_identity.h"
#include "fp3d_iris_layout.h"
#include "fp3d_multiplayer.h"
#include "fp3d_ui_language.h"
#include "json.h"
#include "json_file_path.h"
#include "json_loader.h"
#include "mod_manager.h"
#include "path_info.h"
#include "worldfactory.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fp3d_multiplayer::room_mods
{
namespace
{
namespace fs = std::filesystem;
using fp3d_ui::text;
using namespace std::chrono_literals;
using clock_type = std::chrono::steady_clock;
constexpr size_t chunk = 256 * 1024;
constexpr size_t max_mod = 64 * 1024 * 1024;
constexpr size_t max_total = 128 * 1024 * 1024;
constexpr size_t max_files = 4096;
constexpr size_t max_mods = 128;
constexpr size_t token_size = 36;

void require_valid( bool condition )
{
    if( !condition ) {
        throw std::runtime_error( "Invalid multiplayer mod package" );
    }
}

bool printable( std::string_view s, size_t max_length )
{
    return !s.empty() && s.size() <= max_length &&
           std::none_of( s.begin(), s.end(), []( unsigned char c ) { return c < 32 || c == 127; } );
}

std::string lowercase( std::string str )
{
    for( char &c : str ) {
        if( c >= 'A' && c <= 'Z' ) {
            c = static_cast<char>( c - 'A' + 'a' );
        }
    }
    return str;
}

// Keep both the OS path and the JSON loader's interpretation inside the mod.
// No Windows drive names, alternate streams, devices, or relative traversal.
bool safe_path( const std::string &name )
{
    if( !printable( name, 512 ) || name.find_first_of( "\\:*?\"<>|" ) != std::string::npos ) {
        return false;
    }
    for( size_t pos = 0; ; ) {
        const size_t end = name.find( '/', pos );
        const auto part = lowercase( name.substr( pos, end - pos ) );
        if( part.empty() || part.size() > 200 || part.front() == '.' || part.back() == '.' ||
            part.back() == ' ' ) {
            return false;
        }
        const auto stem = part.substr( 0, part.find( '.' ) );
        if( stem.back() == ' ' ) {
            return false;
        }
        if( stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
            ( stem.size() == 4 && ( stem.compare( 0, 3, "com" ) == 0 ||
                                    stem.compare( 0, 3, "lpt" ) == 0 ) && stem[3] >= '0' && stem[3] <= '9' ) ) {
            return false;
        }
        if( end == std::string::npos ) {
            return true;
        }
        pos = end + 1;
    }
}

bool allowed( const std::string &name )
{
    if( !safe_path( name ) ) {
        return false;
    }
    const auto lower = lowercase( name );
    if( lower.find( "modinfo.json" ) != std::string::npos ) {
        return name == "modinfo.json";
    }
    const auto ext = lower.rfind( '.' );
    const auto suffix = ext == std::string::npos ? "" : lower.substr( ext );
    return suffix == ".json" || suffix == ".png" || suffix == ".jpg" || suffix == ".jpeg" ||
           suffix == ".ogg" || suffix == ".wav" || suffix == ".mo" ||
           lower == "license" || lower == "license.txt" || lower == "license.md" || lower == "copying";
}

bool link( const fs::path &path )
{
#ifdef _WIN32
    const auto flags = GetFileAttributesW( json_file_path( path ).c_str() );
    return flags == INVALID_FILE_ATTRIBUTES || ( flags & FILE_ATTRIBUTE_REPARSE_POINT ) != 0;
#else
    return fs::is_symlink( fs::symlink_status( path ) );
#endif
}

void validate_info( const std::string &bytes, const std::string &id )
{
    require_valid( bytes.size() <= 1024 * 1024 );
    const auto json = json_loader::from_string( bytes );
    bool found = false;
    const auto inspect = [&]( const JsonObject &obj ) {
        obj.allow_omitted_members();
        if( obj.get_string( "type", "" ) != "MOD_INFO" ) {
            return;
        }
        require_valid( !found && obj.get_string( "id" ) == id && !obj.get_bool( "core", false ) &&
                       id != "dda" && id != "." && id != ".." &&
                       id.find_first_of( "#/\\:" ) == std::string::npos );
        auto path = obj.get_string( "path", "" );
        if( path.size() > 1 && path.back() == '/' ) {
            path.pop_back();
        }
        require_valid( path.empty() || path == "." || safe_path( path ) );
        found = true;
    };
    if( json.test_object() ) {
        inspect( json.get_object() );
    } else {
        for( const JsonObject obj : json.get_array() ) {
            inspect( obj );
        }
    }
    require_valid( found );
}

// Length-prefixed byte strings keep filenames and binary assets unambiguous.
// The net channel already handles compression and reliable fragmentation.
void append( std::string &out, const std::string &value )
{
    require_valid( out.size() + 4 + value.size() <= max_mod );
    for( unsigned shift = 0; shift < 32; shift += 8 ) {
        out.push_back( static_cast<char>( ( value.size() >> shift ) & 255 ) );
    }
    out += value;
}

std::string_view take( std::string_view &input )
{
    require_valid( input.size() >= 4 );
    size_t length = 0;
    for( unsigned i = 0; i < 4; ++i ) {
        length |= static_cast<size_t>( static_cast<unsigned char>( input[i] ) ) << ( 8 * i );
    }
    input.remove_prefix( 4 );
    require_valid( length <= input.size() );
    const auto result = input.substr( 0, length );
    input.remove_prefix( length );
    return result;
}

fs::path mod_root( const mod_id &id )
{
    const fs::path source = fs::absolute( id->path.get_unrelative_path() ).lexically_normal();
    for( const auto &base : { PATH_INFO::moddir(), PATH_INFO::user_moddir_path() } ) {
        const auto root = fs::absolute( base.get_unrelative_path() ).lexically_normal();
        const auto relative = source.lexically_relative( root );
        if( relative.empty() || *relative.begin() == ".." || *relative.begin() == "." ) {
            continue;
        }
        fs::path dir = root;
        for( const auto &part : relative ) {
            if( part.empty() ) {
                continue;
            }
            dir /= part;
            require_valid( !link( dir ) );
            const auto info = dir / "modinfo.json";
            if( fs::is_regular_file( info ) && !link( info ) ) {
                return dir;
            }
        }
    }
    return {};
}

entry package( const mod_id &id )
{
    const fs::path root = mod_root( id );
    require_valid( !root.empty() && !id->core && id.str() != "dda" );
    entry result;
    result.id = id.str();
    result.name = id->name();
    if( !printable( result.name, 256 ) ) {
        result.name = result.id;
    }
    std::vector<std::string> paths;
    size_t visited = 0;
    for( fs::recursive_directory_iterator it( root ), end; it != end; ++it ) {
        require_valid( ++visited <= max_files * 4 && it.depth() <= 32 );
        const auto &file = it->path();
        const auto name = file.lexically_relative( root ).generic_u8string();
        if( link( file ) || !safe_path( name ) ||
            ( it->is_directory() && fs::exists( file / "modinfo.json" ) ) ) {
            it.disable_recursion_pending();
            continue;
        }
        if( it->is_regular_file() && allowed( name ) ) {
            require_valid( paths.size() < max_files && fs::hard_link_count( file ) == 1 );
            paths.push_back( name );
        }
    }
    std::sort( paths.begin(), paths.end() );
    require_valid( std::binary_search( paths.begin(), paths.end(), "modinfo.json" ) );
    for( const auto &name : paths ) {
        const auto file = json_file_path( root / fs::u8path( name ) );
        const auto length = fs::file_size( file );
        require_valid( length <= max_mod - result.bytes.size() && !link( file ) );
        std::ifstream stream( file, std::ios::binary );
        std::string bytes( length, '\0' );
        require_valid( stream.read( bytes.data(), bytes.size() ).good() && stream.peek() == EOF );
        if( name == "modinfo.json" ) {
            validate_info( bytes, result.id );
        }
        append( result.bytes, name );
        append( result.bytes, bytes );
    }
    result.size = result.bytes.size();
    result.digest = fp3d_iris::cache_sha256( result.bytes );
    require_valid( result.digest.size() == 64 );
    return result;
}

void unpack( const entry &mod, const fs::path &root )
{
    require_valid( mod.bytes.size() == mod.size && mod.digest.size() == 64 &&
                   fp3d_iris::cache_sha256( mod.bytes ) == mod.digest );
    std::string_view remaining = mod.bytes;
    std::set<std::string> paths;
    while( !remaining.empty() ) {
        const std::string name( take( remaining ) );
        const auto bytes = take( remaining );
        require_valid( paths.size() < max_files && allowed( name ) && paths.insert( lowercase( name ) ).second );
        if( name == "modinfo.json" ) {
            validate_info( std::string( bytes ), mod.id );
        } else if( name.size() > 5 && lowercase( name ).compare( name.size() - 5, 5, ".json" ) == 0 ) {
            const auto data = json_loader::from_string( std::string( bytes ) );
            require_valid( data.test_array() || data.test_object() );
        }
        const auto path = json_file_path( root / fs::u8path( name ) );
        fs::create_directories( path.parent_path() );
        require_valid( !fs::exists( path ) );
        std::ofstream output( path, std::ios::binary );
        output.write( bytes.data(), bytes.size() );
        output.close();
        require_valid( output.good() );
    }
    require_valid( paths.count( "modinfo.json" ) == 1 );
}
} // namespace

std::string catalog::reply( const WORLD &world, const std::string &world_id, const std::string &request )
{
    if( request.size() > 2048 || !fp3d_identity::valid_uuid( request.substr( 0, token_size ) ) ) {
        return {};
    }
    const auto token = request.substr( 0, token_size );
    try {
        const auto query = json_loader::from_string( request.substr( token_size ) ).get_object();
        query.allow_omitted_members();
        const mod_id id( query.get_string( "id" ) );
        if( world_id.empty() || query.get_string( "world" ) != world_id || !id.is_valid() ||
            std::find( world.active_mod_order.begin(), world.active_mod_order.end(), id ) ==
            world.active_mod_order.end() ) {
            return token;
        }
        const int offset = query.get_int( "offset" );
        auto it = offered.find( id.str() );
        if( offset == -1 && it == offered.end() ) {
            if( offered.size() >= max_mods || cached >= max_total ) {
                return token;
            }
            // Cache failures as well. A peer must not repeatedly rescan the disk.
            it = offered.try_emplace( id.str() ).first;
            auto data = package( id );
            require_valid( data.size <= max_total - cached );
            cached += data.size;
            it->second = std::move( data );
        }
        if( it == offered.end() || !it->second.size ) {
            return token;
        }
        const auto &mod = it->second;
        if( offset == -1 ) {
            std::ostringstream buffer;
            JsonOut out( buffer );
            out.start_object();
            out.member( "id", mod.id );
            out.member( "name", mod.name );
            out.member( "size", mod.size );
            out.member( "sha256", mod.digest );
            out.end_object();
            return token + buffer.str();
        }
        if( offset >= 0 && static_cast<size_t>( offset ) < mod.size &&
            offset % chunk == 0 && query.get_string( "sha256" ) == mod.digest ) {
            return token + mod.bytes.substr( offset, chunk );
        }
    } catch( const std::exception & ) {
        // Do not disclose paths or details of host file errors.
    }
    return token;
}

void download::inspect( const JsonObject &offer )
{
    *this = {};
    const bool supported = offer.get_int( "mod_sync", 0 ) == 1;
    std::set<std::string> seen;
    for( const std::string id : offer.get_array( "mods" ) ) {
        require_valid( printable( id, 256 ) && seen.insert( id ).second );
        if( !mod_id( id ).is_valid() ) {
            require_valid( needed.size() < max_mods );
            entry item;
            item.id = id;
            item.name = id;
            needed.push_back( std::move( item ) );
        }
    }
    if( !needed.empty() ) {
        if( supported ) {
            status = stage::checking;
        } else {
            fail( text( "Host does not support transfers. Install the missing mods manually.",
                        "房主版本不支持传输，请手动安装缺失的模组。" ) );
        }
    }
}

void download::start()
{
    if( status == stage::offered && !needed.empty() && expected ) {
        status = stage::downloading;
        current = 0;
        received = 0;
    }
}

void download::cancel()
{
    if( status == stage::downloading ) {
        for( auto &item : needed ) {
            std::string().swap( item.bytes );
        }
        pending.clear();
        received = 0;
        status = stage::offered;
    }
}

void download::fail( const std::string &reason )
{
    cancel();
    pending.clear();
    failure = reason;
    status = stage::failed;
}

void download::tick( const std::string &connection, const std::string &world )
{
    if( status != stage::checking && status != stage::downloading ) {
        return;
    }
    const auto now = clock_type::now();
    if( !pending.empty() ) {
        if( now >= deadline ) {
            fail( text( "Transfer timed out. Retry or install manually.", "传输超时，请重试或手动安装。" ) );
        }
        return;
    }
    const auto &item = needed.at( current );
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "world", world );
    out.member( "id", item.id );
    out.member( "offset", status == stage::checking ? -1 : static_cast<int>( item.bytes.size() ) );
    out.member( "sha256", item.digest );
    out.end_object();
    pending = fp3d_identity::uuid();
    if( pending.empty() || !send_message( connection, fp3d_net::kind::mod_request, pending + buffer.str() ) ) {
        fail( text( "Cannot request mods. Try again.", "无法向房主请求模组，请重试。" ) );
    }
    deadline = now + 45s;
}

void download::receive( const std::string &reply )
{
    if( pending.empty() || reply.compare( 0, pending.size(), pending ) != 0 ) {
        return; // Stale packet after cancellation, retry, or a different offer.
    }
    pending.clear();
    const size_t size = reply.size() - token_size;
    auto &item = needed.at( current );
    try {
        if( status == stage::checking ) {
            if( size ) {
                require_valid( size <= 2048 );
                const auto obj = json_loader::from_string( reply.substr( token_size ) ).get_object();
                obj.allow_omitted_members();
                const auto name = obj.get_string( "name" );
                const auto digest = obj.get_string( "sha256" );
                const int count = obj.get_int( "size" );
                require_valid( obj.get_string( "id" ) == item.id && printable( name, 256 ) &&
                               digest.size() == 64 && digest.find_first_not_of( "0123456789abcdef" ) ==
                               std::string::npos && count > 0 && static_cast<size_t>( count ) <= max_mod &&
                               static_cast<size_t>( count ) <= max_total - expected );
                item.name = name;
                item.digest = digest;
                item.size = count;
                expected += count;
            }
            if( ++current == needed.size() ) {
                if( std::any_of( needed.begin(), needed.end(), []( const entry &e ) { return !e.size; } ) ) {
                    fail( text( "Some mods cannot be shared. Install them manually, then retry.",
                                "房主无法提供部分模组，请手动安装后重试。" ) );
                } else {
                    status = stage::offered;
                }
            }
            return;
        }
        require_valid( status == stage::downloading && size == std::min( chunk, item.size - item.bytes.size() ) );
        item.bytes.append( reply, token_size, size );
        received += size;
        if( item.bytes.size() == item.size && ++current == needed.size() ) {
            install();
            *this = {};
        }
    } catch( const std::exception & ) {
        fail( text( "Mod verification or installation failed. Check available space or install manually.",
                    "模组校验或安装失败，请检查剩余空间，或手动安装。" ) );
    }
}

void download::install()
{
    const auto mods = PATH_INFO::user_moddir_path().get_unrelative_path();
    const auto uuid = fp3d_identity::uuid();
    require_valid( world_generator && !uuid.empty() );
    fs::create_directories( mods );
    require_valid( !link( mods ) );
    // Stage outside both scanned mod roots. Publish the entire set in one rename.
    const auto scratch = mods.parent_path() / ( ".mp-transfer-" + uuid );
    const auto target = mods / ( "Multiplayer-" + uuid );
    require_valid( !fs::exists( target ) && fs::create_directory( scratch ) );
    auto &manager = world_generator->get_mod_manager();
    bool published = false;
    try {
        for( size_t i = 0; i < needed.size(); ++i ) {
            require_valid( !mod_id( needed[i].id ).is_valid() );
            unpack( needed[i], scratch / std::to_string( i ) );
        }
        fs::rename( scratch, target );
        published = true;
        manager.refresh_mod_list();
        for( const auto &item : needed ) {
            require_valid( mod_id( item.id ).is_valid() );
        }
    } catch( ... ) {
        std::error_code ignore;
        fs::remove_all( published ? target : scratch, ignore );
        if( published ) {
            manager.refresh_mod_list();
        }
        throw;
    }
}
} // namespace fp3d_multiplayer::room_mods
