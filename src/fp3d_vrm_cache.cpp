#include "fp3d_vrm_cache.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include "fp3d_iris_layout.h"
#include "fp3d_vrm_cache_fields.h"
#include "fp3d_vrm_file.h"
#include "fp3d_vrm_glb.h"
#include "fp3d_vrm_loader.h"
#include "path_info.h"

namespace fp3d_vrm
{
namespace
{

namespace fs = std::filesystem;
constexpr std::string_view magic = "CDDA-VRM";
constexpr std::uint8_t schema_version = 1;
constexpr std::uint8_t loader_version = 2;
constexpr std::size_t hash_size = 64;
constexpr std::size_t header_size = magic.size() + 4 + 2 * hash_size;
constexpr std::size_t model_limit = 512 * 1024 * 1024;
constexpr std::size_t directory_index_limit = 8 * 1024 * 1024;
constexpr std::size_t animation_limit = 16 * 1024 * 1024;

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
                    if( !std::isfinite( value ) || std::abs( value ) > 1.0e15f ) {
                        throw std::runtime_error( "VRM cache contains a nonfinite or oversized value" );
                    }
                }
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
        void item( T &value ) {
            using U = std::remove_const_t<T>;
            if constexpr( std::is_same_v<U, bool> ) {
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
                const auto count = size( value.size() );
                if constexpr( read ) {
                    consume( count, sizeof( element ) );
                    value.resize( count );
                }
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

std::string verified_payload( const fs::path &file, const char type, const std::string_view key,
                              const std::size_t size_limit )
{
    const file_io::read_file source( file, header_size, size_limit + header_size );
    const auto header = source.read( 0, header_size );
    const std::string prefix = cache_prefix( type );
    if( header.compare( 0, prefix.size(), prefix ) != 0 ||
        std::string_view( header ).substr( prefix.size(), hash_size ) != key ) {
        throw std::runtime_error( "VRM cache versions or content fingerprint changed" );
    }
    auto payload = source.read( header_size, source.size() - header_size );
    if( fp3d_iris::cache_sha256( payload ) != header.substr( prefix.size() + hash_size ) ) {
        throw std::runtime_error( "VRM cache checksum mismatch" );
    }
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

template<typename T>
void save_record( const fs::path &path, const char type, const std::string_view key,
                  const std::size_t limit, const T &record )
{
    const auto root = verified_cache_directory( path.parent_path(), true );
    if( !root ) {
        return;
    }
    std::string payload;
    archive<false> writer( payload, limit );
    writer( record );
    const auto checksum = fp3d_iris::cache_sha256( payload );
    if( digest_string( checksum ) ) {
        std::string header = cache_prefix( type );
        header += key;
        header += checksum;
        atomic_write( *root / path.filename(), header, payload );
    }
}

template<typename T>
T load_record( const fs::path &path, const char type, const std::string_view key, const std::size_t limit )
{
    const auto root = verified_cache_directory( path.parent_path(), false );
    if( !root ) {
        throw std::runtime_error( "VRM cache directory is unavailable" );
    }
    const auto bytes = verified_payload( *root / path.filename(), type, key, limit );
    archive<true> reader( std::string_view( bytes ), limit );
    T record{};
    reader( record );
    if( !reader.at_end() ) {
        throw std::runtime_error( "VRM cache contains extra data" );
    }
    return record;
}

std::string animation_fingerprint( const model &target, const animation_library &source )
{
    // The animation solver depends on topology and pose, independently of images and meshes.
    std::string bytes;
    archive<false> writer( bytes, animation_limit );
    writer( retarget_algorithm_version, retarget_sample_rate, retarget_foot_lock_meters,
            source.content_hash, target.format, target.orientation_to_vrm1,
            target.humanoid, target.node_order );
    const auto count = static_cast<std::uint32_t>( target.nodes.size() );
    writer( count );
    for( const auto &node : target.nodes ) {
        writer( node.parent, node.rest_transform, node.matrix );
    }
    return fp3d_iris::cache_sha256( bytes );
}

bool valid_cached_animations( const retargeted_animations &animations, const model &target,
                              const animation_library &source )
{
    const auto hips = target.humanoid.find( "hips" );
    if( hips == target.humanoid.end() || animations.hips != hips->second || animations.nodes.size() < 15 ||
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

std::filesystem::path game_cache_directory()
{
    return fs::u8path( PATH_INFO::user_dir() ) / "cache" / "playermodels";
}

cached_animations load_cached_animations( const fs::path &cache, const model &target,
        const animation_library &source )
{
    const auto key = cache.empty() ? std::string{} : animation_fingerprint( target, source );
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

std::shared_ptr<const model> load_shared_model( const fs::path &cache, const std::string_view source )
{
    const auto key = fp3d_iris::cache_sha256( source );
    if( auto existing = find_model_resource( key ) ) {
        return existing;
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
