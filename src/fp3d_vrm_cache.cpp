#include "fp3d_vrm_cache.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>

#include "fp3d_iris_layout.h"
#include "fp3d_mmd_rig.h"
#include "fp3d_vrm_cache_fields.h"
#include "fp3d_vrm_file.h"
#include "fp3d_vrm_glb.h"
#include "fp3d_vrm_loader.h"

namespace fp3d_vrm
{
namespace
{

namespace fs = std::filesystem;
constexpr std::string_view magic = "CDDA-VRM";
constexpr std::uint8_t schema_version = 1;
constexpr std::uint8_t loader_version = 3;
constexpr std::size_t hash_size = 64;
constexpr std::size_t header_size = magic.size() + 4 + 2 * hash_size;
constexpr std::size_t model_limit = 512 * 1024 * 1024;
constexpr std::size_t directory_index_limit = 8 * 1024 * 1024;
constexpr std::size_t animation_limit = 16 * 1024 * 1024;
constexpr std::size_t thumbnail_limit = 4 * 1024 * 1024;

using cache_clock = std::chrono::steady_clock;

bool pmx_cache_timing_enabled()
{
    return std::getenv( "CDDA_FP3D_PMX_CACHE_TIMING" ) != nullptr;
}

double cache_elapsed_ms( const cache_clock::time_point start, const cache_clock::time_point end )
{
    return std::chrono::duration<double, std::milli>( end - start ).count();
}

template<typename T> struct is_array : std::false_type {};
template<typename T, std::size_t N> struct is_array<std::array<T, N>> : std::true_type {};
template<typename T> struct is_optional : std::false_type {};
template<typename T> struct is_optional<std::optional<T>> : std::true_type {};
template<typename T> struct is_vector : std::false_type {};
template<typename T, typename A> struct is_vector<std::vector<T, A>> : std::true_type {};
template<typename T> struct is_map : std::false_type {};
template<typename K, typename V, typename C, typename A>
struct is_map<std::map<K, V, C, A>> : std::true_type {};

template<bool read>
class archive
{
    public:
        explicit archive( std::string &output, const std::size_t limit ) : output_( &output ),
            remaining_( limit ) {}
        explicit archive( const std::string_view input, const std::size_t limit ) : input_( input ),
            remaining_( limit ) {}

        template<typename... T>
        void operator()( T &... values ) {
            ( item( values ), ... );
        }

        bool at_end() const {
            return input_.empty();
        }

    private:
        std::string *output_ = nullptr;
        std::string_view input_;
        std::size_t remaining_;

        void consume( const std::size_t count, const std::size_t item_size ) {
            if( count > input_.size() || count > remaining_ / item_size ) {
                throw std::runtime_error( "VRM cache allocation exceeds its byte budget" );
            }
            remaining_ -= count * item_size;
        }

        template<typename T>
        void bytes( T *data, const std::size_t count ) {
            if( count == 0 ) {
                return;
            }
            if constexpr( read ) {
                if( count > input_.size() ) {
                    throw std::runtime_error( "VRM cache is truncated" );
                }
                std::memcpy( data, input_.data(), count );
                input_.remove_prefix( count );
            } else {
                if( count > remaining_ ) {
                    throw std::runtime_error( "VRM cache exceeds the output limit" );
                }
                output_->append( reinterpret_cast<const char *>( data ), count );
                remaining_ -= count;
            }
        }

        template<typename Buffer>
        void floats( const Buffer &data ) {
            if constexpr( read ) {
                for( const auto value : data ) {
                    if( !bounded_float( value ) ) {
                        throw std::runtime_error( "VRM cache contains a nonfinite or oversized value" );
                    }
                }
            }
        }

        template<typename T>
        static bool bounded_float( const T value ) {
            if constexpr( std::is_same_v<T, float> && std::numeric_limits<float>::is_iec559 &&
                          sizeof( float ) == sizeof( std::uint32_t ) ) {
                // Above this IEEE magnitude are all out-of-range numbers, infinities and NaNs.
                return ( std::bit_cast<std::uint32_t>( value ) & 0x7fffffffU ) <=
                       std::bit_cast<std::uint32_t>( 1.0e6f );
            } else {
                return value >= -1.0e6f && value <= 1.0e6f;
            }
        }

        std::uint32_t size( const std::size_t current ) {
            if( current > std::numeric_limits<std::uint32_t>::max() ) {
                throw std::runtime_error( "VRM cache container is too large" );
            }
            auto count = static_cast<std::uint32_t>( current );
            bytes( &count, sizeof( count ) );
            return count;
        }

        template<typename T>
        std::uint32_t vector_size( T &value, std::size_t limit = std::numeric_limits<std::uint32_t>::max() ) {
            const auto count = size( value.size() );
            if( count > limit ) {
                throw std::runtime_error( "Cache vector exceeds its element limit" );
            }
            if constexpr( read ) {
                consume( count, sizeof( typename T::value_type ) );
                value.resize( count );
            }
            return count;
        }

        template<typename T>
        void pmx( T &value ) {
            ( *this )( value.format, value.metadata );
            const unsigned uv_count = value.metadata.additionalUvCount;
            if( uv_count > 4 ) {
                throw std::runtime_error( "Invalid PMX cache UV count" );
            }
            vector_size( value.vertices, 512'000 );
            for( auto &vertex : value.vertices ) {
                ( *this )( vertex.position, vertex.normal, vertex.uv, vertex.weightType, vertex.edgeScale );
                for( unsigned i = 0; i < uv_count; ++i ) {
                    item( vertex.additionalUv[i] );
                }
                switch( vertex.weightType ) {
                    case mmd::PmxWeightType::bdef1:
                        item( vertex.bones[0] );
                        break;
                    case mmd::PmxWeightType::sdef:
                        ( *this )( vertex.sdefC, vertex.sdefR0, vertex.sdefR1 );
                        [[fallthrough]];
                    case mmd::PmxWeightType::bdef2:
                        ( *this )( vertex.bones[0], vertex.bones[1], vertex.weights[0], vertex.weights[1] );
                        break;
                    case mmd::PmxWeightType::bdef4:
                    case mmd::PmxWeightType::qdef:
                        ( *this )( vertex.bones, vertex.weights );
                        break;
                    default:
                        throw std::runtime_error( "Invalid PMX cache weight type" );
                }
            }
            ( *this )( value.indices, value.textures, value.materials, value.bones );
            vector_size( value.morphs, 2048 );
            for( auto &morph : value.morphs ) {
                ( *this )( morph.name, morph.englishName, morph.panel, morph.type );
                vector_size( morph.offsets, 1'000'000 );
                for( auto &offset : morph.offsets ) {
                    item( offset.index );
                    switch( morph.type ) {
                        case 0:
                        case 9:
                            item( offset.scalar );
                            break;
                        case 1:
                            item( offset.vector3 );
                            break;
                        case 2:
                            ( *this )( offset.vector3, offset.vector4 );
                            break;
                        case 3:
                        case 4:
                        case 5:
                        case 6:
                        case 7:
                            item( offset.vector4 );
                            break;
                        case 8:
                            ( *this )( offset.operation, offset.materialVectors );
                            break;
                        case 10:
                            ( *this )( offset.local, offset.vector3, offset.tertiaryVector3 );
                            break;
                        default:
                            throw std::runtime_error( "Invalid PMX cache morph type" );
                    }
                }
            }
            ( *this )( value.displayFrames, value.rigidBodies, value.joints, value.softBodies );
        }

        template<typename T>
        void item( T &value ) {
            using U = std::remove_const_t<T>;
            if constexpr( std::is_same_v<U, mmd::PmxModel> ) {
                pmx( value );
            } else if constexpr( std::is_same_v<U, bool> ) {
                std::uint8_t flag = value;
                bytes( &flag, sizeof( flag ) );
                if constexpr( read ) {
                    if( flag > 1 ) {
                        throw std::runtime_error( "Invalid boolean in VRM cache" );
                    }
                    value = flag != 0;
                }
            } else if constexpr( std::is_arithmetic_v<U> || std::is_enum_v<U> ) {
                bytes( &value, sizeof( value ) );
                if constexpr( std::is_floating_point_v<U> ) {
                    floats( std::array<U, 1>{ value } );
                }
            } else if constexpr( std::is_same_v<U, std::string> ) {
                const auto count = size( value.size() );
                if constexpr( read ) {
                    if( count > 16384 ) {
                        throw std::runtime_error( "VRM cache string is too long" );
                    }
                    consume( count, 1 );
                    value.resize( count );
                }
                bytes( value.data(), count );
            } else if constexpr( is_array<U>::value ) {
                using element = typename U::value_type;
                if constexpr( std::is_arithmetic_v<element> && !std::is_same_v<element, bool> ) {
                    bytes( value.data(), value.size() * sizeof( element ) );
                    if constexpr( std::is_floating_point_v<element> ) {
                        floats( value );
                    }
                } else {
                    for( auto &element_value : value ) {
                        item( element_value );
                    }
                }
            } else if constexpr( is_vector<U>::value ) {
                using element = typename U::value_type;
                const auto count = vector_size( value );
                if constexpr( std::is_arithmetic_v<element> && !std::is_same_v<element, bool> ) {
                    bytes( value.data(), value.size() * sizeof( element ) );
                    if constexpr( std::is_floating_point_v<element> ) {
                        floats( value );
                    }
                } else {
                    for( auto &element_value : value ) {
                        item( element_value );
                    }
                }
            } else if constexpr( is_optional<U>::value ) {
                bool present = value.has_value();
                item( present );
                if( present ) {
                    if constexpr( read ) {
                        value.emplace();
                    }
                    item( *value );
                }
            } else if constexpr( is_map<U>::value ) {
                const auto count = size( value.size() );
                if constexpr( read ) {
                    consume( count, sizeof( typename U::value_type ) + 4 * sizeof( void * ) );
                    for( std::uint32_t i = 0; i < count; ++i ) {
                        typename U::key_type key;
                        typename U::mapped_type entry{};
                        ( *this )( key, entry );
                        if( !value.emplace( std::move( key ), std::move( entry ) ).second ) {
                            throw std::runtime_error( "Duplicate key in VRM cache" );
                        }
                    }
                } else {
                    for( const auto &[key, entry] : value ) {
                        ( *this )( key, entry );
                    }
                }
            } else {
                std::apply( [&]( auto... field ) { ( *this )( value.*field... ); },
                            detail::serialized_fields<U>::members );
            }
        }
};

bool same_path( const fs::path &a, const fs::path &b )
{
    const auto x = file_io::extended_path( a );
    const auto y = file_io::extended_path( b );
    return CompareStringOrdinal( x.c_str(), -1, y.c_str(), -1, TRUE ) == CSTR_EQUAL;
}

std::optional<fs::path> verified_cache_directory( const fs::path &directory, const bool create )
{
    if( directory.empty() ) {
        return std::nullopt;
    }
    std::error_code ec;
    const auto expected = fs::absolute( directory, ec ).lexically_normal();
    if( ec ) {
        return std::nullopt;
    }
    const auto resolved = fs::weakly_canonical( expected, ec );
    if( ec || !same_path( expected, resolved ) ) {
        return std::nullopt;
    }
    if( create ) {
        fs::create_directories( expected, ec );
    }
    if( ec || file_io::is_reparse_point( expected ) || !fs::is_directory( expected, ec ) ) {
        return std::nullopt;
    }
    return expected;
}

bool digest_string( const std::string_view value )
{
    return value.size() == hash_size && value.find_first_not_of( "0123456789abcdef" ) == value.npos;
}

std::string cache_prefix( const char type )
{
    std::string prefix( magic );
    prefix.push_back( type );
    prefix.push_back( schema_version );
    prefix.push_back( loader_version );
    prefix.push_back( sizeof( std::size_t ) );
    return prefix;
}

std::mutex cache_mutation;

file_io::file_handle open_cache_record( const fs::path &path, DWORD access,
                                      BY_HANDLE_FILE_INFORMATION &info )
{
    const auto expected = file_io::extended_path( path );
    HANDLE opened = CreateFileW( expected.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr );
    if( opened == INVALID_HANDLE_VALUE ) {
        return {};
    }
    file_io::file_handle handle( opened );
    if( GetFileType( opened ) != FILE_TYPE_DISK || !GetFileInformationByHandle( opened, &info ) ||
        info.nNumberOfLinks != 1 || ( info.dwFileAttributes &
                                     ( FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT ) ) ||
        !file_io::resolved_inside( opened, expected ) ) {
        return {};
    }
    return handle;
}

std::uint64_t file_time( const FILETIME &time )
{
    return file_io::as_uint64( time.dwHighDateTime, time.dwLowDateTime );
}

void mark_cache_access( const fs::path &path )
{
    BY_HANDLE_FILE_INFORMATION info{};
    auto handle = open_cache_record( path, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, info );
    if( handle ) {
        FILETIME now{};
        GetSystemTimeAsFileTime( &now );
        // Windows does not always maintain atime. Coalesce our updates when
        // several passes or instances open the same record close together.
        constexpr std::uint64_t minutes = 15 * 60 * 10000000ULL;
        const auto accessed = file_time( info.ftLastAccessTime );
        if( file_time( now ) > accessed && file_time( now ) - accessed > minutes ) {
            SetFileTime( handle.get(), nullptr, &now, nullptr );
        }
    }
}

struct record_bytes {
    std::unique_ptr<char[]> storage;
    std::size_t size = 0;

    operator std::string_view() const {
        return { storage.get(), size };
    }
};

template<typename Buffer = std::string>
Buffer verified_payload( const fs::path &file, const char type, const std::string_view key,
                         const std::size_t size_limit )
{
    Buffer payload;
    {
        const file_io::read_file source( file, header_size, size_limit + header_size );
        const auto header = source.read( 0, header_size );
        const std::string prefix = cache_prefix( type );
        if( header.compare( 0, prefix.size(), prefix ) != 0 ||
            std::string_view( header ).substr( prefix.size(), hash_size ) != key ) {
            throw std::runtime_error( "VRM cache versions or content fingerprint changed" );
        }
        const auto size = source.size() - header_size;
        if constexpr( std::is_same_v<Buffer, record_bytes> ) {
            payload = { std::make_unique_for_overwrite<char[]>( size ), size };
            source.read_into( header_size, payload.storage.get(), size );
        } else {
            payload = source.read( header_size, size );
        }
        if( fp3d_iris::cache_sha256( payload ) != header.substr( prefix.size() + hash_size ) ) {
            throw std::runtime_error( "VRM cache checksum mismatch" );
        }
    }
    mark_cache_access( file );
    return payload;
}

void atomic_write( const fs::path &target, const std::string_view header, const std::string_view payload )
{
    static std::atomic<std::uint32_t> sequence{ 0 };
    auto scratch = target;
    scratch += "." + std::to_string( GetCurrentProcessId() ) + "." +
               std::to_string( sequence.fetch_add( 1, std::memory_order_relaxed ) ) + ".tmp";
    const auto temp_path = file_io::extended_path( scratch );
    const auto final_path = file_io::extended_path( target );
    HANDLE opened = CreateFileW( temp_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr );
    if( opened == INVALID_HANDLE_VALUE ) {
        return;
    }
    file_io::file_handle handle( opened );
    if( !file_io::resolved_inside( opened, temp_path ) ) {
        return;
    }
    const auto write = [&]( const std::string_view bytes ) {
        DWORD count = 0;
        return WriteFile( opened, bytes.data(), static_cast<DWORD>( bytes.size() ), &count, nullptr ) &&
               count == bytes.size();
    };
    const bool complete = write( header ) && write( payload ) && FlushFileBuffers( opened );
    handle.reset();
    if( !complete || !MoveFileExW( temp_path.c_str(), final_path.c_str(),
                                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH ) ) {
        DeleteFileW( temp_path.c_str() );
    }
}

void save_payload( const fs::path &path, const char type, const std::string_view key,
                   const std::string_view payload )
{
    const std::lock_guard lock( cache_mutation );
    const auto root = verified_cache_directory( path.parent_path(), true );
    if( !root ) {
        return;
    }
    const auto checksum = fp3d_iris::cache_sha256( payload );
    if( digest_string( checksum ) ) {
        std::string header = cache_prefix( type );
        header += key;
        header += checksum;
        atomic_write( *root / path.filename(), header, payload );
    }
}

template<typename T>
void save_record( const fs::path &path, const char type, const std::string_view key,
                  const std::size_t limit, const T &record )
{
    std::string payload;
    archive<false> writer( payload, limit );
    writer( record );
    save_payload( path, type, key, payload );
}

template<typename T>
T load_record( const fs::path &path, const char type, const std::string_view key, const std::size_t limit )
{
    bool profile = false;
    if constexpr( std::is_same_v<T, mmd::PmxModel> ) {
        profile = pmx_cache_timing_enabled();
    }
    const auto started = profile ? cache_clock::now() : cache_clock::time_point{};
    const auto root = verified_cache_directory( path.parent_path(), false );
    if( !root ) {
        throw std::runtime_error( "VRM cache directory is unavailable" );
    }
    const auto bytes = verified_payload<record_bytes>( *root / path.filename(), type, key, limit );
    const auto read_done = profile ? cache_clock::now() : cache_clock::time_point{};
    archive<true> reader( std::string_view( bytes ), limit );
    T record{};
    reader( record );
    if( !reader.at_end() ) {
        throw std::runtime_error( "VRM cache contains extra data" );
    }
    if( profile ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX cache timing (read_and_hash_ms=%.3f, decode_ms=%.3f)",
                     cache_elapsed_ms( started, read_done ), cache_elapsed_ms( read_done, cache_clock::now() ) );
    }
    return record;
}

std::string animation_fingerprint( const model &target, const std::string &source_hash,
                                   std::optional<unsigned> activity_first = std::nullopt )
{
    // The animation solver depends on topology and pose, independently of images and meshes.
    std::string bytes;
    archive<false> writer( bytes, animation_limit );
    writer( retarget_algorithm_version, retarget_sample_rate, retarget_foot_lock_meters,
            source_hash, target.format, target.orientation_to_vrm1,
            target.humanoid, target.node_order );
    if( target.pmx && !activity_first ) {
        constexpr unsigned pmx_locomotion_solver_version = 1;
        writer( pmx_locomotion_solver_version );
    }
    if( activity_first ) {
        constexpr unsigned activity_solver_version = 1;
        writer( activity_solver_version, *activity_first );
    }
    const auto count = static_cast<std::uint32_t>( target.nodes.size() );
    writer( count );
    for( const auto &node : target.nodes ) {
        writer( node.parent, node.rest_transform, node.matrix );
    }
    return fp3d_iris::cache_sha256( bytes );
}

template<typename Output, typename Source>
bool valid_cached_animations( const Output &animations, const model &target, const Source &source )
{
    const auto hips = target.humanoid.find( "hips" );
    if( animations.clips.size() != source.clips.size() || hips == target.humanoid.end() ||
        animations.hips != hips->second || animations.nodes.size() < 15 ||
        animations.nodes.size() > target.humanoid.size() ||
        std::find( animations.nodes.begin(), animations.nodes.end(), animations.hips ) == animations.nodes.end() ) {
        return false;
    }
    std::vector<bool> humanoid( target.nodes.size() );
    for( const auto &bone : target.humanoid ) {
        humanoid[bone.second] = true;
    }
    auto next = target.node_order.begin();
    for( const auto bone : animations.nodes ) {
        if( bone >= humanoid.size() || !humanoid[bone] || target.nodes[bone].matrix ) {
            return false;
        }
        next = std::find( next, target.node_order.end(), bone );
        if( next == target.node_order.end() ) {
            return false;
        }
        ++next;
    }
    for( std::size_t i = 0; i < animations.clips.size(); ++i ) {
        const auto &actual = animations.clips[i];
        const auto &expected = source.clips[i];
        if( actual.loops != expected.loops || actual.duration != expected.duration ||
            actual.frames.size() != retarget_frame_count( expected.duration ) ) {
            return false;
        }
        for( const auto &frame : actual.frames ) {
            if( frame.rotations.size() != animations.nodes.size() ) {
                return false;
            }
            for( const auto &rotation : frame.rotations ) {
                float length = 0.f;
                for( const float component : rotation ) {
                    length += component * component;
                }
                if( std::abs( length - 1.f ) > .01f ) {
                    return false;
                }
            }
        }
    }
    return true;
}
} // namespace

cache_usage manage_disk_cache( const fs::path &cache, cache_operation operation, std::uint64_t limit )
{
    const std::lock_guard lock( cache_mutation );
    const auto root = verified_cache_directory( cache, false );
    if( !root ) {
        return {};
    }
    struct record {
        fs::path path;
        std::size_t category;
        std::uint64_t bytes;
        std::uint64_t accessed;
    };
    std::vector<record> records;
    cache_usage usage;
    const auto add = [&]( const fs::path &path, std::size_t category ) {
        BY_HANDLE_FILE_INFORMATION info{};
        const auto handle = open_cache_record( path, FILE_READ_ATTRIBUTES, info );
        if( handle ) {
            const auto size = file_io::as_uint64( info.nFileSizeHigh, info.nFileSizeLow );
            usage.categories[category] += size;
            usage.bytes += size;
            if( operation != cache_operation::inspect ) {
                records.push_back( { path, category, size,
                                     std::max( file_time( info.ftLastAccessTime ), file_time( info.ftLastWriteTime ) ) } );
            }
        }
    };
    add( *root / "index.bin", 0 );
    for( std::size_t i = 1; i < cache_categories.size(); ++i ) {
        const auto directory = verified_cache_directory( *root / cache_categories[i], false );
        if( !directory ) {
            continue;
        }
        std::error_code ec;
        for( fs::directory_iterator entry( *directory, ec ), end; !ec && entry != end; entry.increment( ec ) ) {
            const auto name = entry->path().filename().native();
            if( name.size() == hash_size + 4 && name.compare( hash_size, 4, L".bin" ) == 0 &&
                name.find_first_not_of( L"0123456789abcdef" ) == hash_size ) {
                add( entry->path(), i );
            }
        }
    }
    std::sort( records.begin(), records.end(), []( const record &lhs, const record &rhs ) {
        return lhs.accessed < rhs.accessed;
    } );
    FILETIME now{};
    GetSystemTimeAsFileTime( &now );
    constexpr auto retention = 90 * 24 * 60 * 60 * 10000000ULL;
    const auto oldest = file_time( now ) - retention;
    for( const auto &item : records ) {
        if( operation == cache_operation::trim && usage.bytes <= limit && item.accessed >= oldest ) {
            break;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        const auto handle = open_cache_record( item.path, DELETE | FILE_READ_ATTRIBUTES, info );
        FILE_DISPOSITION_INFO disposition{ TRUE };
        if( handle && SetFileInformationByHandle( handle.get(), FileDispositionInfo, &disposition,
                                                 sizeof( disposition ) ) ) {
            usage.bytes -= item.bytes;
            usage.categories[item.category] -= item.bytes;
        }
    }
    return usage;
}

cached_animations load_cached_animations( const fs::path &cache, const model &target,
        const animation_library &source )
{
    const auto key = cache.empty() ? std::string{} : animation_fingerprint( target, source.content_hash );
    if( !digest_string( key ) ) {
        return { retarget_player_animations( target, source ), false };
    }
    const auto destination = cache / "retargeted" / ( key + ".bin" );
    try {
        auto cached = load_record<retargeted_animations>( destination, 'A', key, animation_limit );
        if( valid_cached_animations( cached, target, source ) ) {
            return { std::move( cached ), true };
        }
    } catch( const std::exception & ) {
        // Cache errors do not change the directly computed animation.
    }
    auto animations = retarget_player_animations( target, source );
    try {
        save_record( destination, 'A', key, animation_limit, animations );
    } catch( const std::exception & ) {
        // A read-only or full cache directory still permits animation.
    }
    return { std::move( animations ), false };
}

cached_activity_bank load_cached_activities( const fs::path &cache, const model &target,
        const activity_animation_bank &source, activity_action first )
{
    const auto key = cache.empty() ? std::string{} : animation_fingerprint( target, source.content_hash,
                     static_cast<unsigned>( first ) );
    if( !digest_string( key ) ) {
        return { retarget_activity_animations( target, source, first ), false };
    }
    const auto destination = cache / "activities" / ( key + ".bin" );
    try {
        auto record = load_record<retargeted_activity_bank>( destination, 'E', key, animation_limit );
        if( record.upper_body.size() == record.nodes.size() && valid_cached_animations( record, target, source ) &&
            std::all_of( record.upper_body.begin(), record.upper_body.end(), []( auto value ) { return value <= 1; } ) ) {
            return { std::move( record ), true };
        }
    } catch( const std::exception & ) {
        // Rebuild this bank when its cache record cannot be read.
    }
    auto bank = retarget_activity_animations( target, source, first );
    try {
        save_record( destination, 'E', key, animation_limit, bank );
    } catch( const std::exception & ) {
        // The result still works on read-only volumes.
    }
    return { std::move( bank ), false };
}

cached_pmx load_cached_pmx( const fs::path &cache, std::string_view bytes,
                           const std::string &digest, bool populate_disk )
{
    if( !digest_string( digest ) || bytes.empty() || bytes.size() > fp3d_mmd::pmx_file_limit ) {
        return { fp3d_mmd::parse( bytes ) };
    }
    static std::mutex native_mutex;
    static std::unordered_map<std::string, std::weak_ptr<const mmd::PmxModel>> resident;
    std::shared_ptr<const mmd::PmxModel> existing;
    {
        const std::lock_guard lock( native_mutex );
        const auto found = resident.find( digest );
        if( found != resident.end() ) {
            existing = found->second.lock();
        }
    }
    if( existing && ( !populate_disk || cache.empty() ) ) {
        return { fp3d_mmd::describe_model( std::move( existing ) ), false, true };
    }
    cached_pmx result;
    if( !cache.empty() ) {
        const auto key = fp3d_iris::cache_sha256( "pmx-decoded-v2:" + digest );
        const auto path = cache / "models" / ( key + ".bin" );
        // Matches the decoded allocation ceiling in the game build of libmmd.
        constexpr std::size_t native_limit = 128 * 1024 * 1024;
        try {
            auto decoded = load_record<mmd::PmxModel>( path, 'P', key, native_limit );
            const bool profile = pmx_cache_timing_enabled();
            const auto validation_start = profile ? cache_clock::now() : cache_clock::time_point{};
            const bool valid = fp3d_mmd::valid_cached_pmx( decoded, bytes );
            if( profile ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "fp3d: PMX cache timing (validate_ms=%.3f, valid=%d)",
                             cache_elapsed_ms( validation_start, cache_clock::now() ), valid );
            }
            if( valid ) {
                result.resource = fp3d_mmd::describe_model( existing ? existing :
                                  std::make_shared<const mmd::PmxModel>( std::move( decoded ) ) );
                result.disk_hit = true;
            }
        } catch( const std::exception & ) {
            // The original PMX remains the fallback for any incompatible record.
        }
        if( !result.resource.pmx ) {
            result.resource = existing ? fp3d_mmd::describe_model( existing ) : fp3d_mmd::parse( bytes );
            try {
                if( fp3d_mmd::valid_cached_pmx( *result.resource.pmx, bytes ) ) {
                    save_record( path, 'P', key, native_limit, *result.resource.pmx );
                }
            } catch( const std::exception & ) {
                // Preserve source-load compatibility even if a cache cannot be written.
            }
        }
    } else {
        result.resource = fp3d_mmd::parse( bytes );
    }
    result.memory_hit = static_cast<bool>( existing );
    const std::lock_guard lock( native_mutex );
    std::erase_if( resident, []( const auto &entry ) { return entry.second.expired(); } );
    resident.insert_or_assign( digest, result.resource.pmx );
    return result;
}

cached_image load_cached_pmx_image( const fs::path &cache, std::string_view bytes,
                                    std::string_view digest, unsigned max_edge, bool tga )
{
    if( cache.empty() || !digest_string( digest ) || max_edge == 0 || max_edge > 4096 ) {
        return { decode_pmx_image( bytes, max_edge, tga ), false };
    }
    const auto key = fp3d_iris::cache_sha256( std::string( digest ) + '/' + std::to_string( max_edge ) +
                                            ( tga ? "/tga" : "/image" ) );
    const auto destination = cache / "textures" / ( key + ".bin" );
    const auto limit = std::size_t( max_edge ) * max_edge * 4 + 32;
    try {
        auto image = load_record<image_rgba>( destination, 'T', key, limit );
        if( image.width && image.height && image.width <= max_edge && image.height <= max_edge &&
            image.rgba.size() == std::size_t( image.width ) * image.height * 4 ) {
            return { std::move( image ), true };
        }
    } catch( const std::exception & ) {
        // An unavailable or damaged texture cache is a regular cold load.
    }
    auto image = decode_pmx_image( bytes, max_edge, tga );
    try {
        save_record( destination, 'T', key, limit, image );
    } catch( const std::exception & ) {
        // Keep the decoded image even when persistence is unavailable.
    }
    return { std::move( image ), false };
}

fp3d_mmd::rig_description load_cached_pmx_rig( const fs::path &cache,
        const mmd::PmxModel &source, std::string_view digest, bool &disk_hit )
{
    disk_hit = false;
    if( cache.empty() || !digest_string( digest ) ) {
        return fp3d_mmd::describe_rig( source );
    }
    // External materials do not affect the skeletal, morph or physics mapping.
    const auto key = fp3d_iris::cache_sha256( "pmx-rig-v2:" + std::string( digest ) );
    const auto path = cache / "models" / ( key + ".bin" );
    constexpr std::size_t rig_limit = 8 * 1024 * 1024;
    try {
        auto rig = load_record<fp3d_mmd::rig_description>( path, 'R', key, rig_limit );
        if( fp3d_mmd::valid_cached_rig( source, rig ) ) {
            disk_hit = true;
            return rig;
        }
    } catch( const std::exception & ) {
        // Retain the validated source model and regenerate the derived mapping.
    }
    auto rig = fp3d_mmd::describe_rig( source );
    try {
        save_record( path, 'R', key, rig_limit, rig );
    } catch( const std::exception & ) {
    }
    return rig;
}

fp3d_mmd::mesh_topology load_cached_pmx_topology( const fs::path &cache,
        const mmd::PmxModel &source, std::string_view digest, bool &disk_hit )
{
    disk_hit = false;
    if( cache.empty() || !digest_string( digest ) ) {
        return fp3d_mmd::build_mesh_topology( source );
    }
    const auto key = fp3d_iris::cache_sha256( "pmx-topology-v1:" + std::string( digest ) );
    const auto path = cache / "models" / ( key + ".bin" );
    // The reader allows at most 3 million indices. Each draw stores its local
    // indices and up to one source vertex index per local index.
    constexpr std::size_t topology_limit = 24 * 1024 * 1024;
    try {
        auto topology = load_record<fp3d_mmd::mesh_topology>( path, 'G', key, topology_limit );
        if( fp3d_mmd::valid_mesh_topology( source, topology ) ) {
            disk_hit = true;
            return topology;
        }
    } catch( const std::exception & ) {
        // The verified PMX source can rebuild a missing or damaged record.
    }
    auto topology = fp3d_mmd::build_mesh_topology( source );
    try {
        save_record( path, 'G', key, topology_limit, topology );
    } catch( const std::exception & ) {
    }
    return topology;
}

fp3d_mmd::motion_clip load_cached_vmd( const fs::path &cache, std::string_view bytes,
                                      const std::string &digest )
{
    constexpr std::string_view signature = "Vocaloid Motion Data 0002";
    if( cache.empty() || !digest_string( digest ) || bytes.size() < 58 ||
        bytes.size() > fp3d_mmd::vmd_file_limit || bytes.substr( 0, signature.size() ) != signature ) {
        return fp3d_mmd::parse_motion( bytes );
    }
    const auto path = cache / "motions" / ( digest + ".bin" );
    const auto limit = bytes.size() * 3;
    try {
        auto motion = load_record<mmd::VmdMotion>( path, 'V', digest, limit );
        if( motion.bones.size() <= bytes.size() / 111 && motion.morphs.size() <= bytes.size() / 23 &&
            motion.ik.size() <= bytes.size() / 9 && std::is_sorted( motion.ik.begin(), motion.ik.end(),
        []( const auto & lhs, const auto & rhs ) { return lhs.frame < rhs.frame; } ) ) {
            return fp3d_mmd::normalize_motion( std::move( motion ) );
        }
    } catch( const std::exception & ) {
        // Read the original companion if the derived record is unavailable.
    }
    auto clip = fp3d_mmd::parse_motion( bytes );
    try {
        save_record( path, 'V', digest, limit, *clip.source );
    } catch( const std::exception & ) {
    }
    return clip;
}

std::string load_cached_thumbnail( const fs::path &cache, const file_io::read_file &model_file,
                                   thumbnail_range range )
{
    if( range.size == 0 || range.size > thumbnail_limit || range.offset > model_file.size() ||
        range.size > model_file.size() - range.offset ) {
        throw std::runtime_error( "VRM thumbnail range is outside its limits" );
    }
    if( cache.empty() ) {
        return model_file.read( range.offset, range.size );
    }
    std::string identity;
    archive<false> writer( identity, 128 );
    writer( model_file.signature, range.offset, range.size );
    const auto key = fp3d_iris::cache_sha256( identity );
    if( !digest_string( key ) ) {
        return model_file.read( range.offset, range.size );
    }
    const auto path = cache / "thumbnails" / ( key + ".bin" );
    if( const auto root = verified_cache_directory( path.parent_path(), false ) ) {
        try {
            auto payload = verified_payload( *root / path.filename(), 'H', key, range.size );
            if( payload.size() == range.size ) {
                return payload;
            }
        } catch( const std::exception & ) {
        }
    }
    auto thumbnail = model_file.read( range.offset, range.size );
    try {
        save_payload( path, 'H', key, thumbnail );
    } catch( const std::exception & ) {
    }
    return thumbnail;
}

static cached_model load_model_record( const fs::path &cache, const std::string_view source,
                                       const std::string &key )
{
    auto size = glb::checked_json_size( source, source.size() );
    glb::check_json_depth( source.substr( glb::json_offset, size ) );
    if( cache.empty() || !digest_string( key ) ) {
        return { load_model( source ), false };
    }
    const fs::path path = cache / "models" / ( key + ".bin" );
    try {
        auto cached = load_record<model>( path, 'M', key, model_limit );
        if( valid_cached_model( cached ) ) {
            cached.content_hash = key;
            return { std::move( cached ), true };
        }
    } catch( const std::exception & ) {
        // A cache miss, incompatible version or damaged file all use the source.
    }
    auto parsed = load_model( source );
    try {
        save_record( path, 'M', key, model_limit, parsed );
    } catch( const std::exception & ) {
        // A read-only or full cache must not prevent a valid model from loading.
    }
    return { std::move( parsed ), false };
}

cached_model load_cached_model( const fs::path &cache, const std::string_view source )
{
    return load_model_record( cache, source, fp3d_iris::cache_sha256( source ) );
}

std::shared_ptr<const model> load_shared_model( const fs::path &cache, const std::string_view source,
        bool populate_disk )
{
    const auto key = fp3d_iris::cache_sha256( source );
    if( !populate_disk ) {
        if( auto existing = find_model_resource( key ) ) {
            return existing;
        }
    }
    return share_model_resource( load_model_record( cache, source, key ).resource );
}

std::optional<model_catalog::index> read_cached_index( const fs::path &cache,
        const std::string_view directory_id )
{
    if( cache.empty() ) {
        return std::nullopt;
    }
    const auto key = fp3d_iris::cache_sha256( directory_id );
    if( !digest_string( key ) ) {
        return std::nullopt;
    }
    try {
        auto index = load_record<model_catalog::index>( cache / "index.bin", 'I', key, directory_index_limit );
        if( index.size() <= 512 ) {
            return index;
        }
    } catch( const std::exception & ) {
    }
    return std::nullopt;
}

void write_cached_index( const fs::path &cache, const std::string_view directory_id,
                         const model_catalog::index &entries )
{
    if( cache.empty() ) {
        return;
    }
    const auto key = fp3d_iris::cache_sha256( directory_id );
    if( digest_string( key ) ) {
        try {
            save_record( cache / "index.bin", 'I', key, directory_index_limit, entries );
        } catch( const std::exception & ) {
        }
    }
}

} // namespace fp3d_vrm
