#include "fp3d_ui_language.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_shaderpacks_internal.h"
#include "fp3d_iris_pack.h"
#include "fp3d_iris_layout.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <regex>
#include <set>
#include <system_error>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_process.h>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif
#include "sdl_wrappers.h"
#include "cata_utility.h"
#include "json.h"
#include "path_info.h"
#include "json_loader.h"
#include "options.h"
#include "fp3d_horizons.h"

namespace fp3d_shaderpacks
{
namespace fs = std::filesystem;
namespace detail
{
std::string choice;
std::string report;
std::uint64_t selection_revision = 1;
} // namespace detail
using namespace detail;

namespace
{
bool choice_loaded = false;
std::uint64_t iris_gpu_revision = 0;
bool iris_gpu_active = false;
std::uint64_t dh_gpu_revision = 0;
std::array<unsigned, 3> dh_gpu_draws{};
bool dh_gpu_depth_recorded = false;
bool dh_gpu_depth_sampled = false;
std::string iris_gpu_error;
std::uint64_t dh_gpu_fallback_revision = 0;
std::string dh_gpu_fallback_reason;

bool retired_selection( const std::string &id )
{
    return id == "cinematic" || id == "warm";
}

bool valid_pack_id( const std::string &id )
{
    return !id.empty() && id.size() < 256 && id != "." && id != ".." &&
           id.find_first_of( "\r\n/\\:" ) == std::string::npos && id.find( '\0' ) == std::string::npos;
}

} // namespace

fs::path detail::root_path()
{
    const char *base = SDL_GetBasePath();
    if( base ) {
        const fs::path root = fs::u8path( base ) / "shaderpacks";
        return root;
    }
    std::error_code error;
    return fs::current_path( error ) / "shaderpacks";
}

std::string detail::read_choice( const fs::path &config, const fs::path &packs )
{
    // Older installations kept a single preference beside the executable.
    // A profile's explicit "off" must override that shared default too.
    const auto preference = config / "fp3d_shaderpack.txt";
    std::error_code ec;
    const bool configured = fs::exists( preference, ec );
    if( ec ) {
        return "off";
    }
    std::ifstream file( configured ? preference : packs / ".selected", std::ios::binary );
    std::string saved;
    if( file && std::getline( file, saved ) ) {
        if( !saved.empty() && saved.back() == '\r' ) {
            saved.pop_back();
        }
        if( valid_pack_id( saved ) ) {
            return saved;
        }
    }
    return "off";
}

bool detail::write_choice( const fs::path &config, const std::string &id )
{
    if( config.empty() || !valid_pack_id( id ) ) {
        return false;
    }
    std::error_code ec;
    fs::create_directories( config, ec );
    return !ec && write_to_file( ( config / "fp3d_shaderpack.txt" ).u8string(),
    [&]( std::ostream &output ) {
        output << id << '\n';
    }, nullptr );
}

void detail::restore_choice()
{
    if( choice_loaded ) {
        return;
    }
    choice_loaded = true;
    choice = read_choice( fs::u8path( PATH_INFO::config_dir() ), root_path() );
    if( retired_selection( choice ) ) {
        choice = "off";
        report = fp3d_ui::text( "Legacy built-in shaders are disabled. Using native 3D rendering.", "原有内置光影选项已停用，当前使用原生 3D 画面。" );
    }
}

std::string directory()
{
    return root_path().u8string();
}

bool open_folder()
{
    std::error_code error;
    fs::create_directories( root_path(), error );
    if( error ) {
        report = fp3d_ui::text( "Could not open the shader pack folder: ", "无法打开光影包文件夹：" ) + error.message();
        return false;
    }
#if defined(_WIN32)
    const std::wstring folder = root_path().wstring();
    const auto launched = reinterpret_cast<std::intptr_t>(
                              ShellExecuteW( nullptr, L"open", folder.c_str(),
                                             nullptr, nullptr, SW_SHOWNORMAL ) );
    if( launched <= 32 ) {
        report = fp3d_ui::text( "Windows couldn't open the shader pack folder. Copy the path to open it manually.", "Windows 无法打开光影包文件夹；请复制文件夹路径手动打开。" );
        return false;
    }
    report = fp3d_ui::text( "Opened the shader pack folder in Windows Explorer.", "已在 Windows 资源管理器中打开光影包文件夹。" );
    return true;
#else
    report = fp3d_ui::text( "This platform can't open the folder directly. Copy its path instead.", "当前系统暂不支持直接打开目录；请复制路径。" );
    return false;
#endif
}

std::vector<entry> scan( std::string *scan_error )
{
    if( scan_error ) {
        scan_error->clear();
    }
    restore_choice();
    std::vector<entry> result{
        { "off", fp3d_ui::text( "Shaders Off", "关闭光影" ), fp3d_ui::text( "Use Native GPU Rendering", "使用原生 GPU 画面" ), true }
    };
    std::error_code error;
    fs::create_directories( root_path(), error );
    if( error ) {
        ( scan_error ? *scan_error : report ) = fp3d_ui::text( "Could not create the shaderpacks folder: ", "无法创建 shaderpacks 文件夹：" ) + error.message();
        return result;
    }
    for( fs::directory_iterator it( root_path(), error ),
         end; !error && it != end; it.increment( error ) ) {
        const auto &path = it->path();
        std::error_code entry_error;
        const auto id = path.filename().u8string();
        if( !valid_pack_id( id ) || id == "off" || retired_selection( id ) ||
            ( !it->is_directory( entry_error ) &&
                               ( path.extension() != ".zip" || !it->is_regular_file( entry_error ) ) ) ) {
            continue;
        }
        const auto iris = fp3d_iris::inspect_pack( path );
        const bool iris_candidate = iris.error.empty() && !iris.programs.empty();
        const std::string note = iris_candidate ? fp3d_ui::text( "Available for Cataclysm Iris; pipeline validation pending", "可选用于 Cataclysm Iris，等待管线验证" ) :
                                 iris.error.empty() ? fp3d_ui::text( "No recognized Iris shader programs", "无可识别的 Iris 光影程序" ) : iris.error;
        result.push_back( { id, id, note, iris_candidate } );
    }
    if( error ) {
        ( scan_error ? *scan_error : report ) = fp3d_ui::text( "Error scanning the shader pack folder: ", "扫描光影文件夹时发生错误：" ) + error.message();
    }
    return result;
}

namespace
{
std::shared_ptr<const fp3d_iris::pack_source> iris_original_pack;

fs::path iris_configuration_path()
{
    return fs::u8path( PATH_INFO::user_dir() ) / "iris-options" / fs::u8path( choice + ".json" );
}

void load_iris_configuration( fp3d_iris::pack_source &pack )
{
    const auto path = iris_configuration_path();
    std::error_code ec;
    const auto size = fs::file_size( path, ec );
    if( ec == std::errc::no_such_file_or_directory ) {
        fp3d_iris::configure_pack_source( pack, {} );
        return;
    }
    try {
        if( ec || size > 1024 * 1024 ) {
            throw std::runtime_error( fp3d_ui::text( "Could not read the shader settings file", "无法读取光影设置文件" ) );
        }
        std::ifstream input( path, std::ios::binary );
        std::string text( size, '\0' );
        if( !input.read( text.data(), text.size() ) ) {
            throw std::runtime_error( fp3d_ui::text( "Could not read the shader settings file", "无法读取光影设置文件" ) );
        }
        const auto json = json_loader::from_string( std::move( text ) );
        const auto object = json.get_object();
        object.allow_omitted_members();
        fp3d_iris::shader_configuration configuration;
        configuration.profile = object.get_string( "profile", "" );
        if( object.has_member( "overrides" ) && !object.read( "overrides", configuration.overrides ) ) {
            throw std::runtime_error( fp3d_ui::text( "Invalid shader option format", "光影选项格式错误" ) );
        }
        fp3d_iris::configure_pack_source( pack, configuration );
        if( !( pack.configuration == configuration ) ) {
            pack.configuration_warning = fp3d_ui::text( "The shader pack changed. Some saved settings were reset to defaults.", "当前光影包已变更，部分已保存的设置已使用默认值。" );
        }
    } catch( const std::exception & ) {
        fp3d_iris::configure_pack_source( pack, {} );
        pack.configuration_warning = fp3d_ui::text( "Could not read saved shader settings. Using compatible defaults.", "无法读取已保存的光影设置，已使用兼容默认值。" );
    }
}
} // namespace

iris_selection selected_iris_pack()
{
    restore_choice();
    static iris_selection current{};
    const bool dh_enabled = choice != "off" && get_option<bool>( "FP3D_HORIZONS_DH" ) &&
                            fp3d_horizons::selected_mode() == fp3d_horizons::mode::advanced;
    if( !dh_enabled ) {
        dh_gpu_fallback_revision = 0;
        dh_gpu_fallback_reason.clear();
    }
    const bool wants_dh = dh_enabled && selection_revision != dh_gpu_fallback_revision;
    const auto has_dh_files = []( const fp3d_iris::pack_source &source ) {
        return std::any_of( source.programs.begin(), source.programs.end(), []( const std::string &path ) {
            return std::string_view( path ).substr( path.find_last_of( '/' ) + 1 ) == "dh_terrain";
        } );
    };
    if( current.revision == selection_revision && current.source &&
        current.want_dh != ( wants_dh && has_dh_files( *current.source ) ) ) {
        ++selection_revision;
    }
    if( current.revision != selection_revision ) {
        current.revision = selection_revision;
        current.source.reset();
        current.want_dh = false;
        if( choice == "off" ) {
            iris_original_pack.reset();
        } else {
            const auto path = root_path() / fs::u8path( choice );
            if( !iris_original_pack || iris_original_pack->path != path ) {
                iris_original_pack = std::make_shared<const fp3d_iris::pack_source>(
                                         fp3d_iris::prepare_pack_source( path ) );
            }
            auto configured = std::make_shared<fp3d_iris::pack_source>( *iris_original_pack );
            if( configured->error.empty() ) {
                load_iris_configuration( *configured );
            }
            current.source = std::move( configured );
            current.want_dh = wants_dh && has_dh_files( *current.source );
        }
    }
    return current;
}

namespace
{
iris_compile_state compile_state;
std::future<iris_compile_state> compile_future;
struct iris_compile_job {
    explicit iris_compile_job( std::uint64_t revision ) : revision( revision ) {}
    const std::uint64_t revision;
    std::atomic<bool> stop{ false };
    std::atomic<size_t> total{ 0 };
    std::atomic<size_t> completed{ 0 };
};
std::shared_ptr<iris_compile_job> compile_job;
std::set<std::string> iris_device_features;
std::string iris_device_key;

bool load_iris_texture_metadata( const fp3d_iris::pack_source &pack, const std::string &path,
                                 iris_sampled_texture &texture, iris_compile_state &result )
{
    std::string data;
    const std::string metadata = path + ".mcmeta";
    if( std::binary_search( pack.inventory.files.begin(), pack.inventory.files.end(), metadata ) ) {
        if( !fp3d_iris::read_pack_asset( pack, metadata, data ) || data.size() > 64 * 1024 ) {
            result.diagnostics.push_back( "Cannot read Iris texture metadata: " + metadata );
            return false;
        }
        try {
            const auto json = json_loader::from_string( std::move( data ) );
            const auto root = json.get_object();
            root.allow_omitted_members();
            if( root.has_member( "texture" ) ) {
                const auto sampler = root.get_object( "texture" );
                sampler.allow_omitted_members();
                texture.sampling.linear = sampler.get_bool( "blur", texture.sampling.linear );
                texture.sampling.repeat = !sampler.get_bool( "clamp", !texture.sampling.repeat );
            }
        } catch( const std::exception &error ) {
            result.diagnostics.push_back( "Invalid Iris texture metadata: " + metadata + ": " + error.what() );
            return false;
        }
    }
    return true;
}

bool load_iris_png( const fp3d_iris::pack_source &pack, const std::string &path,
                    iris_sampled_texture &texture, iris_compile_state &result )
{
    std::string data;
    if( fs::u8path( path ).extension() != ".png" || !fp3d_iris::read_pack_asset( pack, path, data ) ||
        data.size() < 24 || data.compare( 0, 8, "\x89PNG\r\n\x1a\n" ) != 0 ||
        data.compare( 12, 4, "IHDR" ) != 0 ) {
        result.diagnostics.push_back( "Cannot read Iris texture PNG: " + path );
        return false;
    }
    const auto dimension = [&]( size_t start ) {
        unsigned value = 0;
        for( size_t i = start; i < start + 4; ++i ) {
            value = value << 8 | static_cast<unsigned char>( data[i] );
        }
        return value;
    };
    texture.width = dimension( 16 );
    texture.height = dimension( 20 );
    if( !texture.width || !texture.height || texture.width > 2048 || texture.height > 2048 ) {
        result.diagnostics.push_back( "Iris texture PNG size is unsupported: " + path );
        return false;
    }
    const std::unique_ptr<SDL_IOStream, decltype( &SDL_CloseIO )> io(
        SDL_IOFromConstMem( data.data(), data.size() ), SDL_CloseIO );
    const SDL_Surface_Ptr decoded( io ? IMG_LoadPNG_IO( io.get() ) : nullptr );
    const SDL_Surface_Ptr rgba( decoded ? SDL_ConvertSurface( decoded.get(), SDL_PIXELFORMAT_RGBA32 ) : nullptr );
    if( !rgba || rgba->w != static_cast<int>( texture.width ) ||
        rgba->h != static_cast<int>( texture.height ) ) {
        result.diagnostics.push_back( "Cannot decode Iris texture PNG: " + path );
        return false;
    }
    const size_t row_bytes = texture.width * 4;
    texture.bytes.resize( row_bytes * texture.height );
    for( unsigned y = 0; y < texture.height; ++y ) {
        std::memcpy( texture.bytes.data() + y * row_bytes,
                     static_cast<const std::uint8_t *>( rgba->pixels ) + static_cast<size_t>( y ) * rgba->pitch,
                     row_bytes );
    }
    return true;
}

bool load_iris_raw_texture( const fp3d_iris::pack_source &pack, const std::vector<std::string> &parts,
                           iris_sampled_texture &texture, iris_compile_state &result )
{
    texture.volume = parts.size() == 8 && parts[1] == "TEXTURE_3D";
    if( !texture.volume && !( parts.size() == 7 && parts[1] == "TEXTURE_2D" ) ) {
        result.diagnostics.push_back( "Unsupported Iris raw texture declaration: " + parts.front() );
        return false;
    }
    const auto dimension = []( const std::string &text, unsigned &value ) {
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars( text.data(), end, value );
        return parsed.ec == std::errc{} && parsed.ptr == end && value > 0 && value <= 2048;
    };
    if( !dimension( parts[3], texture.width ) || !dimension( parts[4], texture.height ) ||
        ( texture.volume && !dimension( parts[5], texture.depth ) ) ) {
        result.diagnostics.push_back( "Invalid Iris raw texture dimensions: " + parts.front() );
        return false;
    }
    const auto &channels = parts[parts.size() - 2];
    const auto &encoding = parts.back();
    const bool r8 = parts[2] == "R8" && channels == "RED" && encoding == "UNSIGNED_BYTE";
    const bool rgb16f = parts[2] == "RGB16F" && channels == "RGB" && encoding == "HALF_FLOAT";
    if( !r8 && !rgb16f ) {
        result.diagnostics.push_back( "Unsupported Iris raw texture format: " + parts.front() );
        return false;
    }
    const auto texels = static_cast<std::uint64_t>( texture.width ) * texture.height * texture.depth;
    if( texels * ( r8 ? 1 : 8 ) > 16 * 1024 * 1024 ) {
        result.diagnostics.push_back( "Iris raw texture exceeds the decoded size limit: " + parts.front() );
        return false;
    }
    std::string data;
    if( !fp3d_iris::read_pack_asset( pack, parts.front(), data ) ||
        data.size() != texels * ( r8 ? 1 : 6 ) ) {
        result.diagnostics.push_back( "Iris raw texture size does not match its declaration: " + parts.front() );
        return false;
    }
    texture.format = r8 ? iris_texture_format::r8 : iris_texture_format::rgba16f;
    texture.sampling = { true, false };
    if( r8 ) {
        texture.bytes.assign( data.begin(), data.end() );
    } else {
        texture.bytes.resize( texels * 8 );
        for( size_t i = 0; i < texels; ++i ) {
            auto *pixel = texture.bytes.data() + i * 8;
            std::memcpy( pixel, data.data() + i * 6, 6 );
            // SDL GPU exposes RGBA16F. Extend each RGB texel with binary16 1.0.
            pixel[6] = 0;
            pixel[7] = 0x3c;
        }
    }
    return true;
}

std::string iris_texture_family( const std::string &program )
{
    if( program == "final" ) {
        return "composite";
    }
    if( program == "shadow" || program.compare( 0, 7, "shadow_" ) == 0 ) {
        return "gbuffers";
    }
    const auto end = program.find_first_of( "0123456789_" );
    return program.substr( 0, end );
}

void load_iris_custom_textures( const fp3d_iris::pack_source &pack, iris_compile_state &result )
{
    const auto &declarations = result.properties.custom_textures;
    std::set<std::string> failed;
    for( const auto &stage : result.stages ) {
        const auto family = iris_texture_family( stage.program );
        for( const auto &sampler : stage.layout.samplers ) {
            auto declaration = declarations.find( { family, sampler.name, sampler.type } );
            if( declaration == declarations.end() ) {
                declaration = declarations.find( { "", sampler.name, sampler.type } );
                if( declaration == declarations.end() ) {
                    continue;
                }
            }
            const auto &key = declaration->first;
            const auto &parts = declaration->second;
            const auto image = "packTexture/" + key[0] + "/" + key[1] + "/" + key[2];
            if( failed.count( image ) ) {
                continue;
            }
            if( result.textures.count( image ) == 0 ) {
                iris_sampled_texture texture;
                const bool loaded = parts.size() == 1 ? load_iris_png( pack, parts.front(), texture, result ) :
                                    load_iris_raw_texture( pack, parts, texture, result );
                if( !loaded || !load_iris_texture_metadata( pack, parts.front(), texture, result ) ) {
                    failed.insert( image );
                    continue;
                }
                result.textures.emplace( image, std::move( texture ) );
            }
            const auto [bound, inserted] = result.texture_bindings[stage.program].emplace( sampler.name, image );
            if( !inserted && bound->second != image ) {
                result.diagnostics.push_back( "Conflicting Iris texture types for " + sampler.name + " in " +
                                              stage.program );
            }
        }
    }
}

void load_iris_storage_buffers( const fp3d_iris::pack_source &pack, iris_compile_state &result )
{
    std::map<unsigned, unsigned> sizes;
    for( const auto &stage : result.stages ) {
        for( const auto &buffer : stage.layout.storage_buffers ) {
            sizes[buffer.index] = std::max( sizes[buffer.index], buffer.minimum_size );
        }
    }
    for( const auto &[index, minimum] : sizes ) {
        const auto property = result.properties.storage_buffers.find( index );
        const auto name = "bufferObject." + std::to_string( index );
        if( property == result.properties.storage_buffers.end() ) {
            result.diagnostics.push_back( "Missing Iris SSBO declaration: " + name );
            continue;
        }
        const auto &spec = property->second;
        if( !spec.scale && spec.bytes < minimum ) {
            result.diagnostics.push_back( "Iris SSBO is smaller than its shader layout: " + name );
        }
        if( !spec.initial_data.empty() ) {
            std::string data;
            if( !fp3d_iris::read_pack_asset( pack, spec.initial_data, data ) || data.size() > spec.bytes ) {
                result.diagnostics.push_back( "Invalid Iris SSBO initialization data for " + name );
            } else {
                result.storage_initializers.emplace( index, std::move( data ) );
            }
        }
    }
}

void load_iris_noise( const fp3d_iris::pack_source &pack, iris_compile_state &result )
{
    std::optional<unsigned> resolution;
    bool used = false;
    for( const auto &stage : result.stages ) {
        used |= std::any_of( stage.layout.samplers.begin(), stage.layout.samplers.end(), []( const auto &sampler ) {
            return sampler.name == "noisetex";
        } );
        if( stage.layout.noise_resolution ) {
            if( resolution && resolution != stage.layout.noise_resolution ) {
                result.diagnostics.emplace_back( "Conflicting Iris noise texture resolutions" );
                return;
            }
            resolution = stage.layout.noise_resolution;
        }
    }
    if( !used ) {
        return;
    }

    iris_sampled_texture noise;
    const auto &path = result.properties.noise_texture;
    if( path.empty() ) {
        noise.width = noise.height = resolution.value_or( 256 );
        noise.bytes.resize( static_cast<size_t>( noise.width ) * noise.height * 4, 255 );
        // Stable white-noise RGB, independent of the game's random stream.
        std::uint32_t random = 0x811c9dc5u;
        for( size_t i = 0; i < noise.bytes.size(); ++i ) {
            if( i % 4 != 3 ) {
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
                noise.bytes[i] = static_cast<std::uint8_t>( random >> 24 );
            }
        }
    } else if( !load_iris_png( pack, path, noise, result ) ||
               !load_iris_texture_metadata( pack, path, noise, result ) ) {
        return;
    }
    result.textures.emplace( "noisetex", std::move( noise ) );
}

struct iris_compiler_location {
    std::string python;
    std::string script;
    std::string dxc;
};

iris_compiler_location locate_iris_compiler()
{
    // Resolve relative to the game executable, not the current directory or PATH.
    // Keep explicit development overrides only as a fallback for unbundled builds.
    if( const char *base = SDL_GetBasePath() ) {
        const fs::path root = fs::u8path( base ) / "iris";
        const fs::path python = root / "python" / "python.exe";
        const fs::path script = root / "compile-iris-d3d12.py";
        const fs::path bin = root / "bin";
        const fs::path dxc = bin / "dxc.exe";
        std::error_code ec;
        const auto present = [&]( const fs::path & p ) {
            return fs::is_regular_file( p, ec );
        };
        if( present( python ) && present( script ) && present( dxc ) &&
            present( bin / "dxcompiler.dll" ) && present( bin / "dxil.dll" ) &&
            present( bin / "glslangValidator.exe" ) && present( bin / "spirv-val.exe" ) &&
            present( bin / "spirv-cross.exe" ) ) {
            return { python.u8string(), script.u8string(), dxc.u8string() };
        }
    }
    const char *script = SDL_getenv( "CATA_IRIS_COMPILER" );
    const char *python = SDL_getenv( "CATA_IRIS_PYTHON" );
    const char *dxc = SDL_getenv( "CATA_IRIS_DXC" );
    if( !script || !*script ) {
        return {};
    }
    return { python && *python ? python : "python", script, dxc ? dxc : "" };
}

struct iris_process_result {
    int code;
    std::string log;
    bool started;
};

constexpr std::array<const char *, 5> iris_host_defines{
    // Virtual material records use the flattened, namespaced block registry.
    "--define=IS_IRIS=1", "--define=MC_VERSION=11300", "--define=MC_HAND_DEPTH=0.125",
    "--define=MC_SHADOW_QUALITY=1.0", "--define=MC_RENDER_QUALITY=1.0"
};
constexpr std::string_view iris_feature_prefix = "IRIS_FEATURE_";

void append_iris_defines( std::vector<std::string> &args, const std::set<std::string> &features,
                          bool dh = false )
{
    args.insert( args.end(), iris_host_defines.begin(), iris_host_defines.end() );
    for( const auto &feature : features ) {
        args.emplace_back( "--define=" + std::string( iris_feature_prefix ) + feature + "=1" );
    }
    if( dh ) {
        args.emplace_back( "--define=DISTANT_HORIZONS=1" );
        // Iris StandardMacros and the DH API EDhApiBlockMaterial indices.
        static constexpr std::array<const char *, 16> dh_blocks{
            "UNKNOWN", "LEAVES", "STONE", "WOOD", "METAL", "DIRT", "LAVA", "DEEPSLATE", "SNOW",
            "SAND", "TERRACOTTA", "NETHER_STONE", "WATER", "GRASS", "AIR", "ILLUMINATED"
        };
        for( size_t i = 0; i < dh_blocks.size(); ++i ) {
            args.emplace_back( "--define=DH_BLOCK_" + std::string( dh_blocks[i] ) + "=" + std::to_string( i ) );
        }
    }
}

#if defined(_WIN32)
// CreateProcess requires Windows argv quoting, including backslashes before quotes.
std::wstring iris_quote_arg( const std::wstring &arg )
{
    std::wstring result = L"\"";
    size_t slashes = 0;
    for( wchar_t ch : arg ) {
        if( ch == L'\\' ) {
            ++slashes;
            continue;
        }
        result.append( ch == L'"' ? slashes * 2 + 1 : slashes, L'\\' );
        slashes = 0;
        result.push_back( ch );
    }
    result.append( slashes * 2, L'\\' );
    return result + L"\"";
}

struct iris_win_handle {
    HANDLE value = nullptr;
    ~iris_win_handle() {
        reset();
    }
    void reset() {
        if( value && value != INVALID_HANDLE_VALUE ) {
            CloseHandle( value );
        }
        value = nullptr;
    }
};

iris_process_result run_hidden_iris_compiler( const std::vector<std::string> &args )
{
    if( args.empty() ) {
        return { -1, "Empty Iris compiler command", false };
    }
    std::wstring command;
    for( const auto &arg : args ) {
        if( !command.empty() ) {
            command += L' ';
        }
        command += iris_quote_arg( fs::u8path( arg ).wstring() );
    }
    auto error = []( const char *operation ) -> iris_process_result {
        const DWORD code = GetLastError();
        return { -1, std::string( operation ) + ": Win32 error " + std::to_string( code ), false };
    };
    SECURITY_ATTRIBUTES sa{ sizeof( SECURITY_ATTRIBUTES ), nullptr, TRUE };
    iris_win_handle read_pipe, write_pipe, input, child, thread;
    if( !CreatePipe( &read_pipe.value, &write_pipe.value, &sa, 0 ) ||
        !SetHandleInformation( read_pipe.value, HANDLE_FLAG_INHERIT, 0 ) ) {
        return error( "Iris compiler pipe" );
    }
    input.value = CreateFileW( L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr );
    if( input.value == INVALID_HANDLE_VALUE ) {
        return error( "Iris compiler stdin" );
    }
    SIZE_T attribute_size = 0;
    InitializeProcThreadAttributeList( nullptr, 1, 0, &attribute_size );
    std::vector<unsigned char> storage( attribute_size );
    auto *attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>( storage.data() );
    if( !InitializeProcThreadAttributeList( attributes, 1, 0, &attribute_size ) ) {
        return error( "Iris compiler process attributes" );
    }
    HANDLE inherited[] = { write_pipe.value, input.value };
    if( !UpdateProcThreadAttribute( attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                    inherited, sizeof( inherited ), nullptr, nullptr ) ) {
        auto result = error( "Iris compiler handle list" );
        DeleteProcThreadAttributeList( attributes );
        return result;
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof( startup );
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = input.value;
    startup.StartupInfo.hStdOutput = write_pipe.value;
    startup.StartupInfo.hStdError = write_pipe.value;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    // CREATE_NO_WINDOW retains the actual exit code and redirected logs, unlike
    // SDL's detached/background mode. Do not invoke a shell.
    const BOOL started = CreateProcessW( nullptr, command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                                        nullptr, nullptr, &startup.StartupInfo, &info );
    const DWORD create_error = started ? ERROR_SUCCESS : GetLastError();
    DeleteProcThreadAttributeList( attributes );
    if( !started ) {
        SetLastError( create_error );
        return error( "Iris compiler launch" );
    }
    child.value = info.hProcess;
    thread.value = info.hThread;
    write_pipe.reset();
    input.reset();
    std::string log;
    char buffer[4096];
    DWORD count = 0;
    // Drain the pipe completely even after reaching the diagnostic limit.
    while( ReadFile( read_pipe.value, buffer, sizeof( buffer ), &count, nullptr ) && count ) {
        if( log.size() < 2048 ) {
            log.append( buffer, std::min<size_t>( count, 2048 - log.size() ) );
        }
    }
    if( WaitForSingleObject( child.value, INFINITE ) != WAIT_OBJECT_0 ) {
        return { -1, "Iris compiler wait failed: " + log, true };
    }
    DWORD exit_code = 0;
    if( !GetExitCodeProcess( child.value, &exit_code ) ) {
        return { -1, "Iris compiler exit status unavailable: " + log, true };
    }
    return { static_cast<int>( exit_code ), std::move( log ), true };
}
#endif

iris_process_result run_iris_compiler( const std::vector<std::string> &args )
{
#if defined(_WIN32)
    return run_hidden_iris_compiler( args );
#else
    std::vector<const char *> argv;
    for( const auto &arg : args ) {
        argv.push_back( arg.c_str() );
    }
    argv.push_back( nullptr );
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty( props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data() );
    SDL_SetNumberProperty( props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP );
    SDL_SetBooleanProperty( props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true );
    std::unique_ptr<SDL_Process, decltype( &SDL_DestroyProcess )> process(
        SDL_CreateProcessWithProperties( props ), SDL_DestroyProcess );
    SDL_DestroyProperties( props );
    if( !process ) {
        return { -1, SDL_GetError(), false };
    }
    int code = -1;
    size_t size = 0;
    std::unique_ptr<void, decltype( &SDL_free )> log( SDL_ReadProcess( process.get(), &size, &code ), SDL_free );
    return { code, log ? std::string( static_cast<const char *>( log.get() ),
                                    std::min<size_t>( size, 2048 ) ) : SDL_GetError(), true };
#endif
}

// Fast path is deliberately limited to the self-contained toolchain: for
// developer overrides, PATH resolution can change independently of this game.
void cache_field( std::string &key, std::string_view value )
{
    key += std::to_string( value.size() ) + ':';
    key.append( value.data(), value.size() );
}

std::string iris_fast_identity( const fp3d_iris::pack_source &pack,
                               const std::string &python, const std::string &script,
                               const std::string &dxc, const std::set<std::string> &features,
                               const std::string &device_key, const std::string &archive_hash )
{
    using namespace fp3d_iris;
    try {
        const auto root = fs::u8path( script ).parent_path();
        if( fs::u8path( python ) != root / "python" / "python.exe" ||
            fs::u8path( dxc ) != root / "bin" / "dxc.exe" ) {
            return {};
        }
        std::string identity = "cataclysm-iris-fast-cache-v2";
        cache_field( identity, device_key );
        cache_field( identity, std::to_string( pack.effective_options.values.size() ) );
        for( const auto &[name, value] : pack.effective_options.values ) {
            cache_field( identity, name );
            cache_field( identity, value );
        }
        cache_field( identity, std::to_string( pack.effective_options.programs.size() ) );
        for( const auto &[name, enabled] : pack.effective_options.programs ) {
            cache_field( identity, name );
            cache_field( identity, enabled ? "1" : "0" );
        }
        for( const auto &path : { fs::u8path( script ), fs::u8path( python ) } ) {
            const auto hash = cache_file_sha256( path );
            if( hash.empty() ) { return {}; }
            cache_field( identity, hash );
        }
        std::map<std::string, std::string> tools;
        for( const auto &directory : { root / "bin", root / "python" } ) {
            for( const auto &entry : fs::directory_iterator( directory ) ) {
                if( entry.is_regular_file() && ( entry.path().extension() == ".exe" ||
                                                 entry.path().extension() == ".dll" ) ) {
                    const auto hash = cache_file_sha256( entry.path() );
                    if( hash.empty() ) { return {}; }
                    tools.emplace( directory.filename().u8string() + "/" +
                                   entry.path().filename().u8string(), hash );
                }
            }
        }
        for( const auto &[name, hash] : tools ) {
            cache_field( identity, name );
            cache_field( identity, hash );
        }
        // Include the effective (option-substituted) source, even for folders.
        for( const auto &[name, text] : pack.text.files ) {
            cache_field( identity, name );
            const auto hash = cache_sha256( text );
            if( hash.empty() ) { return {}; }
            cache_field( identity, hash );
        }
        if( pack.path.extension() == ".zip" ) {
            if( archive_hash.empty() ) { return {}; }
            cache_field( identity, archive_hash );
        }
        cache_field( identity, pack.program_directory );
        for( const auto &feature : features ) {
            cache_field( identity, feature );
        }
        for( const auto *define : iris_host_defines ) {
            cache_field( identity, define );
        }
        return cache_sha256( std::move( identity ) );
    } catch( const std::exception & ) {
        return {};
    }
}

std::string iris_invocation_key( const std::string &identity,
                                 const std::string &source,
                                 const std::vector<std::string> &args )
{
    using namespace fp3d_iris;
    if( identity.empty() ) { return {}; }
    std::string key = identity;
    cache_field( key, cache_sha256( source ) );
    // args[2] is a unique temporary source path, args[3] the output path.
    for( size_t i = 4; i < args.size(); ++i ) {
        cache_field( key, args[i] );
        if( args[i] == "--link-vertex-layout" && i + 1 < args.size() ) {
            const auto hash = cache_file_sha256( fs::u8path( args[i + 1] ) );
            if( hash.empty() ) { return {}; }
            cache_field( key, hash );
        }
    }
    return cache_sha256( std::move( key ) );
}

bool iris_cache_matches( const fs::path &stamp, const std::string &key,
                         const std::vector<fs::path> &files )
{
    if( key.empty() ) { return false; }
    std::ifstream in( stamp, std::ios::binary );
    std::string line;
    if( !std::getline( in, line ) || line != key ) { return false; }
    for( const auto &file : files ) {
        const auto hash = fp3d_iris::cache_file_sha256( file );
        if( hash.empty() || !std::getline( in, line ) || line != hash ) { return false; }
    }
    return in.peek() == EOF;
}

void iris_cache_publish( const fs::path &stamp, const std::string &key,
                         const std::vector<fs::path> &files )
{
    if( key.empty() ) { return; }
    std::string content = key + '\n';
    for( const auto &file : files ) {
        const auto hash = fp3d_iris::cache_file_sha256( file );
        if( hash.empty() ) { return; }
        content += hash + '\n';
    }
    auto temp = stamp;
    temp += "." + std::to_string( SDL_GetPerformanceCounter() ) + ".tmp";
    std::ofstream out( temp, std::ios::binary | std::ios::trunc );
    out << content;
    out.close();
    std::error_code ec;
    if( out ) {
        fs::remove( stamp, ec );
        ec.clear();
        fs::rename( temp, stamp, ec );
    }
    fs::remove( temp, ec );
}

fp3d_iris::property_macros probe_iris_property_macros( const fp3d_iris::pack_source &pack,
        const fs::path &cache, const std::string &python, const std::string &script,
        const std::set<std::string> &device_features, const std::string &identity, bool dh = false )
{
    using namespace fp3d_iris;
    property_macros active;
    if( dh ) {
        active.emplace( "DISTANT_HORIZONS", "1" );
    }
    for( const auto &feature : device_features ) {
        active.emplace( std::string( iris_feature_prefix ) + feature, "1" );
    }
    const std::regex identifier( "[A-Za-z_][A-Za-z_0-9]*" );
    std::set<std::string> names;
    for( const auto &[file, document] : pack.properties.documents ) {
        if( file != "shaders.properties" && file != "block.properties" &&
            file != "entity.properties" && file != "item.properties" ) {
            continue;
        }
        for( const auto &record : document ) {
            const bool condition = record.directive &&
                                   ( record.key == "if" || record.key == "elif" ||
                                     record.key == "ifdef" || record.key == "ifndef" );
            const bool program = !record.directive && record.key.compare( 0, 8, "program." ) == 0;
            if( !condition && !program ) {
                continue;
            }
            const std::string expression = record.value.substr( 0, record.value.find( "//" ) );
            for( std::sregex_iterator token( expression.begin(), expression.end(), identifier ), end;
                 token != end; ++token ) {
                const auto name = token->str();
                if( name != "defined" && name != "true" && name != "false" &&
                    name.compare( 0, iris_feature_prefix.size(), iris_feature_prefix ) != 0 ) {
                    names.insert( name );
                }
            }
        }
    }
    if( names.empty() ) {
        return active;
    }
    // Prefer the display pass as the pack-wide option context.
    std::string entry;
    std::string stage;
    for( const auto &program : pack.programs ) {
        const auto &files = pack.inventory.programs.at( program );
        const auto slash = program.rfind( '/' );
        const bool final = program.substr( slash == program.npos ? 0 : slash + 1 ) == "final";
        if( ( entry.empty() || final ) && files.count( shader_stage::fragment ) ) {
            entry = files.at( shader_stage::fragment );
            stage = "frag";
            if( final ) {
                break;
            }
        } else if( entry.empty() && files.count( shader_stage::vertex ) ) {
            entry = files.at( shader_stage::vertex );
            stage = "vert";
        }
    }
    if( entry.empty() ) {
        return active;
    }
    const auto expanded = expand_includes( pack.text, entry );
    if( !expanded.error.empty() ) {
        throw std::runtime_error( expanded.error );
    }
    const auto stem = "properties-" + std::to_string( SDL_GetPerformanceCounter() );
    const auto input = cache / ( stem + ".glsl" );
    const auto output = cache / ( stem + ".json" );
    struct probe_files {
        const fs::path &input;
        const fs::path &output;
        bool written = false;
        ~probe_files() {
            if( !written ) { return; }
            std::error_code ignored;
            fs::remove( input, ignored );
            fs::remove( output, ignored );
        }
    };
    probe_files cleanup{ input, output };
    std::vector<std::string> args{ python, script, input.u8string(), output.u8string(), "--stage",
                                  stage, "--preprocess-only" };
    append_iris_defines( args, device_features, dh );
    for( const auto &name : names ) {
        args.emplace_back( "--probe-macro=" + name );
    }
    const auto key = iris_invocation_key( identity, expanded.source, args );
    const auto cached = cache / "property-macros.json";
    const auto stamp = cache / "property-macros.fast";
    const bool hit = iris_cache_matches( stamp, key, { cached } );
    if( !hit ) {
        cleanup.written = true;
        std::ofstream source( input, std::ios::binary | std::ios::trunc );
        source << expanded.source;
        source.close();
        if( !source ) {
            throw std::runtime_error( "Cannot write Iris property macro probe" );
        }
        const auto probe = run_iris_compiler( args );
        if( !probe.started || probe.code != 0 ) {
            throw std::runtime_error( "Iris property macro probe failed: " + probe.log );
        }
    }
    std::ifstream result( hit ? cached : output, std::ios::binary );
    std::string json( std::istreambuf_iterator<char>{ result }, std::istreambuf_iterator<char>{} );
    const auto root = json_loader::from_string( std::move( json ) );
    const auto object = root.get_object();
    object.allow_omitted_members();
    for( const auto &name : names ) {
        if( object.has_member( name ) ) {
            active.emplace( name, object.get_string( name ) );
        }
    }
    if( !hit && !key.empty() ) {
        std::error_code ignored;
        fs::copy_file( output, cached, fs::copy_options::overwrite_existing, ignored );
        if( !ignored ) { iris_cache_publish( stamp, key, { cached } ); }
    }
    return active;
}

// Photon reads albedo through read_tex. Filter only solid terrain here, leaving
// original alpha, parallax detail, shadow coverage and pack-owned images alone.
static void adapt_terrain_minification( std::string &source )
{
    const std::string read = "read_tex(gtexture)";
    const auto begin = source.find( "void main() {" );
    if( begin == std::string::npos || source.find( read, begin ) == std::string::npos ||
        source.find( "uniform sampler2D gtexture;" ) == std::string::npos ||
        source.find( "in vec2 uv;" ) == std::string::npos ||
        source.find( "cata_iris_filtered_atlas" ) != std::string::npos ) {
        return;
    }
    const std::string filtered = "cata_terrain_color(uv, " + read + ")";
    for( auto pos = source.find( read, begin ); pos != std::string::npos;
         pos = source.find( read, pos + filtered.size() ) ) {
        source.replace( pos, read.size(), filtered );
    }
    source.insert( begin, R"glsl(
uniform sampler2D cata_iris_filtered_atlas;
vec4 cata_terrain_level(vec2 coord, vec2 tile, float level) {
    // Clamp each mip independently. A single inset for both levels produces
    // visible seams when the coarser filter crosses a material boundary.
    float inset = 0.5 * exp2(level);
    vec2 p = clamp(coord, tile + inset, tile + (64.0 - inset));
    return textureLod(cata_iris_filtered_atlas, p / 2048.0, level);
}
vec4 cata_terrain_color(vec2 coord, vec4 original) {
    vec2 p = coord * 2048.0;
    vec2 dx = dFdx(p), dy = dFdy(p);
    float footprint = max(dot(dx, dx), dot(dy, dy));
    if (footprint <= 1.0) return original;
    float lod = min(6.0, 0.5 * log2(footprint));
    vec2 tile = floor(p / 64.0) * 64.0;
    vec4 a = cata_terrain_level(p, tile, floor(lod));
    vec4 b = cata_terrain_level(p, tile, ceil(lod));
    vec4 filtered = mix(a, b, fract(lod));
    // Do not darken the edges of cutouts with transparent neighbours.
    return vec4(mix(original.rgb, filtered.rgb, smoothstep(0.9, 1.0, filtered.a)), original.a);
}
)glsl" );
}

// Photon 1.4 samples one cloud pixel per 4x4 block and normally fills the
// remaining pixels from history. On a disocclusion, spatially reconstruct
// the current samples rather than displaying the raw repeated block.
// Match the actual shader interface and statements, not a pack filename.
// The original archive remains untouched and the modified source is hashed.
static void adapt_cloud_disocclusion( std::string &source )
{
    const std::string marker = "disocclusion = disocclusion || world_age_changed;";
    const std::string begin = "if (disocclusion) {";
    const std::string end = "history.z = ambient_scattering;";
    const auto at = source.find( marker );
    if( at == std::string::npos ||
        source.find( "clouds_checkerboard_offsets" ) == std::string::npos ||
        source.find( "out vec4 clouds_history" ) == std::string::npos ||
        source.find( "out vec3 clouds_data" ) == std::string::npos ) {
        return;
    }
    const auto first = source.find( begin, at + marker.size() );
    const auto last = first == std::string::npos ? first : source.find( end, first );
    if( last == std::string::npos ) {
        return;
    }
    const auto close = source.find( '}', last + end.size() );
    if( close == std::string::npos ) {
        return;
    }
    source.replace( first, close - first + 1, R"glsl(if (disocclusion) {
        // Cataclysm Iris: reconstruct newly exposed sky from the current low
        // resolution samples, independent of stale temporal data.
        ivec2 phase = clouds_checkerboard_offsets[frameCounter % checkerboard_area];
        vec2 grid = (vec2(dst_texel) - vec2(phase)) / float(CLOUDS_TEMPORAL_UPSCALING);
        ivec2 base = ivec2(floor(grid));
        vec2 weight = fract(grid);
        ivec2 hi = max(ivec2(0), ivec2(vec2(textureSize(colortex9, 0)) * taau_render_scale) - 1);
        ivec2 a = clamp(base, ivec2(0), hi);
        ivec2 b = clamp(base + ivec2(1, 0), ivec2(0), hi);
        ivec2 c = clamp(base + ivec2(0, 1), ivec2(0), hi);
        ivec2 d = clamp(base + ivec2(1, 1), ivec2(0), hi);
        vec4 lo = mix(texelFetch(colortex9, a, 0), texelFetch(colortex9, b, 0), weight.x);
        vec4 up = mix(texelFetch(colortex9, c, 0), texelFetch(colortex9, d, 0), weight.x);
        clouds_history = max0(mix(lo, up, weight.y));
        float scatter_lo = mix(texelFetch(colortex10, a, 0).y, texelFetch(colortex10, b, 0).y, weight.x);
        float scatter_up = mix(texelFetch(colortex10, c, 0).y, texelFetch(colortex10, d, 0).y, weight.x);
        clouds_data = vec3(apparent_distance, 1.0, mix(scatter_lo, scatter_up, weight.y));
        return;
    })glsl" );
    source.replace( at, marker.size(),
                    "disocclusion = disocclusion || world_age_changed || frameCounter == 0;" );
}

bool graphics_only_discards( const fp3d_iris::pack_text &pack, const fp3d_iris::program_source_job &job )
{
    using fp3d_iris::shader_stage;
    if( job.stages.size() != 2 || !job.stages.count( shader_stage::vertex ) ||
        !job.stages.count( shader_stage::fragment ) ) {
        return false;
    }
    const auto vertex = pack.files.find( job.stages.at( shader_stage::vertex ) );
    const auto fragment = pack.files.find( job.stages.at( shader_stage::fragment ) );
    // Match only whole, standalone entry points with no inputs or side effects.
    // A conditional discard or custom target directive still needs a real pass.
    static const std::string header = R"([ \t]*#version[ \t]+(?:400|410|420|430|440|450|460)(?:[ \t]+(?:core|compatibility))?[ \t]*\r?\n\s*)";
    static const std::regex fixed_position( header +
            R"(void\s+main\s*\(\s*\)\s*\{\s*gl_Position\s*=\s*vec4\s*\(\s*-?1\.0\s*\)\s*;\s*\}\s*)" );
    static const std::regex unconditional_discard( header +
            R"(void\s+main\s*\(\s*\)\s*\{\s*discard\s*;\s*\}\s*)" );
    return vertex != pack.files.end() && fragment != pack.files.end() &&
           std::regex_match( vertex->second, fixed_position ) &&
           std::regex_match( fragment->second, unconditional_discard );
}

std::string_view native_graphics_fallback( std::string_view program )
{
    // Each entry names the feature available when the pack-specific draw is
    // unavailable. Other unresolved programs stay blocking.
    static const std::map<std::string_view, std::string_view> reasons{
        { "gbuffers_block_translucent", fp3d_ui::text( "Translucent blocks use native CDDA blending", "透明方块沿用 CDDA 原生混合" ) },
        { "gbuffers_clouds", fp3d_ui::text( "Using native CDDA clouds and weather inputs", "采用 CDDA 原生云层和天气输入" ) },
        { "gbuffers_damagedblock", fp3d_ui::text( "Using native CDDA damage visuals", "采用 CDDA 原生破坏表现" ) },
        { "gbuffers_entities_glowing", fp3d_ui::text( "Using native entity rendering without a separate glowing outline", "保留原生实体绘制，缺少独立发光轮廓" ) },
        { "gbuffers_lightning", fp3d_ui::text( "Retaining native CDDA flashes and scene lightning parameters", "保留 CDDA 原生闪光和场景闪电参数" ) },
        { "gbuffers_line", fp3d_ui::text( "Using native interaction outlines and aiming guides", "使用原生交互轮廓和瞄准线" ) },
        { "gbuffers_skybasic", fp3d_ui::text( "Using native CDDA sky inputs", "采用 CDDA 原生天空输入" ) },
        { "gbuffers_skytextured", fp3d_ui::text( "Using native sun and moon inputs when allowed by the shader pack", "使用光影包允许的原生太阳和月亮输入" ) },
        { "gbuffers_spidereyes", fp3d_ui::text( "Using native creature sprites without a separate eye overlay", "保留原生怪物贴图，缺少独立眼睛叠层" ) },
        { "gbuffers_textured", fp3d_ui::text( "Using the native pipeline for general translucency", "以原生管线绘制通用透明内容" ) },
        { "gbuffers_voxels", fp3d_ui::text( "Using CDDA world models without the voxel extension", "使用 CDDA 世界模型，体素扩展未启用" ) },
        { "shadow_voxels", fp3d_ui::text( "Using compatible geometry shadows without the voxel shadow extension", "使用已适配的几何阴影，体素阴影扩展未启用" ) }
    };
    const auto found = reasons.find( program );
    return found == reasons.end() ? std::string_view{} : found->second;
}

bool check_required_iris_features( const std::vector<std::string> &required,
                                   const std::set<std::string> &device_features, iris_compile_state &result )
{
    for( const auto &feature : required ) {
        if( !device_features.count( feature ) ) {
            result.diagnostics.push_back( "Unsupported required Iris feature: " + feature );
            result.missing_required_features = true;
        }
    }
    return !result.missing_required_features;
}

iris_compile_state compile_iris_sources( iris_selection selection, fs::path cache,
        const std::string &python, const std::string &script, const std::string &dxc,
        const std::set<std::string> &device_features, iris_compile_job &progress,
        std::string identity, const std::string &archive_hash, bool dh_variant = false )
{
    using namespace fp3d_iris;
    iris_compile_state result;
    result.revision = selection.revision;
    const auto &properties = selection.source->properties;
    const auto document = properties.documents.find( "shaders.properties" );
    const bool conditional_requirements = document != properties.documents.end() &&
                                         std::any_of( document->second.begin(), document->second.end(),
    []( const auto &record ) {
        return record.conditional && record.key == "iris.features.required";
    } );
    // Reject a known unmet requirement before GLSL preprocessing can fail on
    // the same capability and hide the reason the pack cannot be loaded.
    if( !conditional_requirements &&
        !check_required_iris_features( properties.required_features, device_features, result ) ) {
        return result;
    }
    std::error_code ec;
    const auto start = std::chrono::steady_clock::now();
    // Limit disk growth to four variants per pack and DH mode. The full
    // invocation digest still decides validity when two settings share a slot.
    if( !identity.empty() ) {
        cache /= "variant-" + std::to_string( static_cast<unsigned char>( identity.front() ) % 4 );
    }
    fs::create_directories( cache, ec );
    if( ec ) {
        result.diagnostics.push_back( "Cannot create Iris cache: " + ec.message() );
        return result;
    }
    if( dh_variant && !identity.empty() ) {
        cache_field( identity, "horizons-native-dh-interface-1" );
    }
    size_t fast_hits = 0;
    size_t compiler_calls = 0;
    const auto macros = probe_iris_property_macros( *selection.source, cache, python, script,
                        device_features, identity, dh_variant );
    const auto dh = inspect_distant_horizons( *selection.source, macros );
    result.dh_terrain_detected = dh.terrain;
    result.dh_water_detected = dh.water;
    result.dh_shadow_detected = dh.shadow;
    result.dh_declarations_invalid = dh.invalid;
    if( dh_variant && ( !dh.terrain || !dh.water || dh.invalid ) ) {
        result.dh_fallback = "DH terrain and water require active graphics pairs.";
        return result;
    }
    result.dh_variant = dh_variant;
    // The published Photon 1.4 terrain programs move foliage/water, not its
    // ordinary opaque cube and slab materials. Do not assume this for modified
    // ZIPs, directory copies, or a pack with depth-altering parallax enabled.
    const auto &options = selection.source->effective_options.values;
    const auto pom = options.find( "POM" );
    const bool parallax = pom != options.end() && pom->second != "false" && pom->second != "0";
    result.verified_opaque_camera_coverage = !parallax &&
            selection.source->path.filename() == "photon_v1.4.zip" &&
            archive_hash ==
            "da0929b38f5fd99befaaa8cd141cbf60e1fad05b92d916d0eeeee7c79f86c0fd";
    auto plan = prepare_pack_compilation( *selection.source, macros );
    if( !plan.error.empty() ) {
        result.diagnostics.push_back( plan.error );
        return result;
    }
    result.properties = std::move( plan.properties );
    if( conditional_requirements &&
        !check_required_iris_features( result.properties.required_features, device_features, result ) ) {
        return result;
    }
    std::set<std::string> optional_features;
    for( const auto &feature : result.properties.optional_features ) {
        if( device_features.count( feature ) ) {
            optional_features.insert( feature );
        } else {
            result.unavailable_optional_features.push_back( feature );
        }
    }
    progress.total = plan.programs.size();
    for( size_t index = 0; index < plan.programs.size() && !progress.stop; ++index ) {
        progress.completed = index;
        const auto &job = plan.programs[index];
        const bool dh_geometry = job.name == "dh_terrain" || job.name == "dh_water" || job.name == "dh_shadow";
        if( ( dh_geometry && !dh_variant ) || job.name == "dh_generic" ) {
            continue;
        }
        if( job.error.empty() && !result.properties.buffer_flips.count( job.name ) &&
            graphics_only_discards( selection.source->text, job ) ) {
            result.inactive_graphics_programs.push_back( job.name );
            if( job.name == "gbuffers_skybasic" ) {
                result.native_sky.background = false;
            } else if( job.name == "gbuffers_clouds" ) {
                result.native_sky.clouds = false;
            } else if( job.name == "gbuffers_skytextured" ) {
                result.native_sky.sun = result.native_sky.moon = false;
            }
            continue;
        }
        // CDDA has no enchanted armor overlay or Minecraft beacon geometry.
        // Keep the omitted programs visible in compatibility reporting.
        if( job.name == "gbuffers_armor_glint" || job.name == "gbuffers_beaconbeam" ) {
            result.unused_minecraft_programs.push_back( job.name );
            continue;
        }
        const bool water = job.name == "gbuffers_water";
        const bool hand = is_iris_hand_program( job.name );
        const bool translucent_entity = job.name == "gbuffers_entities_translucent";
        std::vector<std::string> optional_geometry_diagnostics;
        auto &program_diagnostics = water ? result.water_diagnostics :
                                    hand || translucent_entity ? optional_geometry_diagnostics : result.diagnostics;
        const size_t first_stage = result.stages.size();
        const bool shadow = is_iris_shadow_program( job.name ) || job.name == "dh_shadow";
        const bool terrain = is_iris_terrain_program( job.name ) || is_iris_model_program( job.name );
        const bool native_geometry = dh_geometry || shadow || terrain || water || hand ||
                                     translucent_entity ||
                                     job.name == "gbuffers_weather";
        const bool geometry = job.name.compare( 0, 8, "gbuffers" ) == 0 || job.name == "shadow" ||
                              job.name.compare( 0, 7, "shadow_" ) == 0;
        const size_t compute = job.stages.count( shader_stage::compute );
        const size_t graphics = job.stages.count( shader_stage::vertex ) + job.stages.count( shader_stage::fragment );
        if( geometry && !native_geometry && job.error.empty() && graphics == 2 &&
            job.stages.size() == graphics && !result.properties.buffer_flips.count( job.name ) &&
            !result.properties.viewports.count( job.name ) ) {
            const auto fallback = native_graphics_fallback( job.name );
            if( !fallback.empty() ) {
                result.graphics_fallbacks.emplace( job.name, fallback );
                if( job.name == "gbuffers_skytextured" ) {
                    const auto vanilla_disc = [&]( const char *name ) {
                        const auto &pack = *selection.source;
                        const auto option = pack.settings.options.find( name );
                        if( option == pack.settings.options.end() || !option->second.toggle ) {
                            return true;
                        }
                        const auto setting = pack.effective_options.values.find( name );
                        return ( setting == pack.effective_options.values.end() ?
                                 option->second.default_value : setting->second ) == "true";
                    };
                    result.native_sky.sun = vanilla_disc( "VANILLA_SUN" );
                    result.native_sky.moon = vanilla_disc( "VANILLA_MOON" );
                }
                continue;
            }
        }
        if( !job.error.empty() || ( geometry && !native_geometry ) ||
            ( compute && geometry ) || job.stages.size() != graphics + compute ) {
            const auto error = job.error.empty() ? "Unsupported Iris program: " + job.name : job.error;
            if( hand ) {
                result.graphics_fallbacks.emplace( job.name, error );
            } else {
                program_diagnostics.push_back( error );
            }
            continue;
        }
        fs::path vertex_layout;
        for( const auto &[kind, name] : job.stages ) {
            if( progress.stop ) {
                break;
            }
            if( kind == shader_stage::fragment && vertex_layout.empty() ) {
                program_diagnostics.push_back( name + ": Iris requires a successfully compiled vertex interface" );
                continue;
            }
            auto expanded = expand_includes( selection.source->text, name );
            if( !expanded.error.empty() ) {
                program_diagnostics.push_back( expanded.error );
                continue;
            }
            const std::string stage = kind == shader_stage::vertex ? "vert" :
                                      kind == shader_stage::fragment ? "frag" : "comp";
            const bool dh_surface = job.name == "dh_terrain" || job.name == "dh_water";
            if( kind == shader_stage::fragment ) {
                adapt_cloud_disocclusion( expanded.source );
                if( is_iris_terrain_program( job.name ) ) {
                    adapt_terrain_minification( expanded.source );
                }
                if( dh_surface ) {
                    use_native_dh_coverage( expanded.source );
                }
            } else if( kind == shader_stage::vertex && dh_surface ) {
                preserve_native_dh_vertex_positions( expanded.source );
            } else if( kind == shader_stage::vertex && dh_variant && water ) {
                align_native_dh_water_edges( expanded.source );
            }
            const std::string stem = std::to_string( index ) + "." + stage;
            const auto input = cache / ( stem + "." + std::to_string( SDL_GetPerformanceCounter() ) + ".glsl" );
            const auto output = cache / ( stem + ".dxil" );
            const auto replay_output = cache / ( stem + ".replay.dxil" );
            std::vector<std::string> args{ python, script, input.u8string(), output.u8string(), "--stage",
                    stage, "--auto-pack-bindings", "--format", "dxil", "--reflect", "--cache" };
            append_iris_defines( args, optional_features, dh_variant );
            if( native_geometry ) {
                args.push_back( "--native-atlas-coverage" );
            }
            if( stage == "vert" ) {
                args.push_back( terrain || translucent_entity ? "--native-terrain-vertices" :
                                shadow ? "--native-shadow-vertices" :
                                native_geometry ? "--native-world-vertices" : "--fullscreen-vertices" );
                if( native_geometry ) {
                    args.push_back( "--camera-relative-vertices" );
                }
                if( dh_geometry ) {
                    args.push_back( "--native-dh-vertices" );
                }
                if( water ) {
                    args.push_back( "--water-corner-lights" );
                }
                if( shadow ) {
                    args.insert( args.end(), { "--shadow-replay-output", replay_output.u8string() } );
                }
            } else if( stage == "frag" ) {
                args.insert( args.end(), { "--link-vertex-layout", vertex_layout.u8string() } );
                if( job.name == "dh_water" ) {
                    args.push_back( "--native-dh-water-depth" );
                }
            }
            if( stage == "comp" || ( stage == "vert" && shadow ) ) {
                for( const auto &[image, description] : result.properties.custom_images ) {
                    args.insert( args.end(), { "--pack-image-format", image + "=" + description.format } );
                }
            }
            if( !dxc.empty() ) {
                args.insert( args.end(), { "--dxc", dxc } );
            }
            if( selection.source->path.extension() == ".zip" ) {
                args.insert( args.end(), { "--pack-archive", selection.source->path.u8string() } );
            }
            const auto fast_key = iris_invocation_key( identity, expanded.source, args );
            auto stamp = output;
            stamp += ".fast";
            auto metadata = output;
            metadata += ".json";
            std::vector<fs::path> fast_files{ output, metadata };
            compiled_shader artifact;
            compiled_shader replay;
            bool fast_hit = false;
            if( !fast_key.empty() ) {
                artifact = load_compiled_shader( output );
                if( artifact.error.empty() && !artifact.layout.cache_key.empty() ) {
                    const bool needs_replay = shadow && kind == shader_stage::vertex &&
                                              artifact.layout.shadow_replay_sha256.has_value();
                    if( needs_replay ) {
                        auto replay_metadata = replay_output;
                        replay_metadata += ".json";
                        fast_files.insert( fast_files.end(), { replay_output, replay_metadata } );
                    }
                    fast_hit = iris_cache_matches( stamp, fast_key, fast_files );
                    if( fast_hit && needs_replay ) {
                        replay = load_compiled_shader( replay_output );
                        fast_hit = replay.error.empty() && !replay.layout.cache_key.empty() &&
                                   replay.layout.compute && replay.layout.compute->shadow_replay_buffers &&
                                   replay.layout.bytecode_sha256 == *artifact.layout.shadow_replay_sha256;
                    }
                }
            }
            iris_process_result invocation{ 0, {}, true };
            if( fast_hit ) {
                ++fast_hits;
            } else {
                std::ofstream source( input, std::ios::binary | std::ios::trunc );
                source << expanded.source;
                source.close();
                if( !source ) {
                    fs::remove( input, ec );
                    program_diagnostics.push_back( "Cannot write Iris source: " + input.u8string() );
                    continue;
                }
                fs::remove( stamp, ec );
                ++compiler_calls;
                invocation = run_iris_compiler( args );
                fs::remove( input, ec );
            }
            if( !invocation.started ) {
                result.diagnostics.push_back( name + ": " + invocation.log );
                return result;
            }
            if( invocation.code != 0 ) {
                program_diagnostics.push_back( name + ": " + invocation.log );
                continue;
            }
            if( !fast_hit ) {
                artifact = load_compiled_shader( output );
            }
            if( !artifact.error.empty() || artifact.layout.cache_key.empty() ) {
                program_diagnostics.push_back( name + ": " + ( artifact.error.empty() ?
                                              "Compiler did not produce an Iris cache key" : artifact.error ) );
                continue;
            }
            if( kind == shader_stage::vertex ) {
                if( shadow && artifact.layout.shadow_replay_sha256 ) {
                    if( !fast_hit ) {
                        replay = load_compiled_shader( replay_output );
                    }
                    if( !replay.error.empty() || replay.layout.cache_key.empty() || !replay.layout.compute ||
                        !replay.layout.compute->shadow_replay_buffers ||
                        replay.layout.bytecode_sha256 != *artifact.layout.shadow_replay_sha256 ) {
                        program_diagnostics.push_back( name + ": invalid Iris shadow replay artifact: " + replay.error );
                        continue;
                    }
                    result.stages.push_back( { job.name, "comp", replay_output, replay.layout.cache_key,
                                               std::move( replay.layout ) } );
                }
                vertex_layout = output;
                vertex_layout += ".json";
            }
            if( !fast_hit ) {
                fast_files = { output, metadata };
                if( shadow && kind == shader_stage::vertex && artifact.layout.shadow_replay_sha256 ) {
                    auto replay_metadata = replay_output;
                    replay_metadata += ".json";
                    fast_files.insert( fast_files.end(), { replay_output, replay_metadata } );
                }
                iris_cache_publish( stamp, fast_key, fast_files );
            }
            result.stages.push_back( { job.name, stage, output, artifact.layout.cache_key,
                                       std::move( artifact.layout ) } );
        }
        if( ( water || hand || translucent_entity ) && !program_diagnostics.empty() ) {
            // A failed optional geometry stage invalidates the pair. Its
            // surviving interface must not be used to prepare pack textures.
            result.stages.resize( first_stage );
            if( hand || translucent_entity ) {
                result.graphics_fallbacks.emplace( job.name, optional_geometry_diagnostics.front() );
            }
        }
    }
    if( !progress.stop ) {
        if( result.dh_variant ) {
            for( const std::string_view program : { "dh_terrain", "dh_water" } ) {
                const auto count = std::count_if( result.stages.begin(), result.stages.end(), [&]( const auto &stage ) {
                    return stage.program == program && ( stage.stage == "vert" || stage.stage == "frag" );
                } );
                if( count != 2 ) {
                    result.diagnostics.push_back( "Incomplete DH graphics pair: " + std::string( program ) );
                }
            }
        }
        progress.completed = plan.programs.size();
        SDL_Log( "Cataclysm Iris fast cache: %zu hits, %zu shader compiler calls, %lld ms",
                 fast_hits, compiler_calls, static_cast<long long>(
                     std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - start ).count() ) );
        // Use the widest positive bounds across compiled variants. Never
        // tighten the map projection itself or discard shadow replay inputs.
        float distance = 0.f;
        float multiplier = 0.f;
        bool unlimited = false;
        std::optional<float> voxel;
        auto &limits = result.properties.shadow_bounds;
        for( const auto &stage : result.stages ) {
            const auto &layout = stage.layout;
            limits.resolution = layout.shadow_resolution.value_or( limits.resolution );
            distance = std::max( distance, layout.shadow_distance.value_or( 0.f ) );
            if( layout.shadow_render_mul ) {
                unlimited |= *layout.shadow_render_mul == 0.f;
                multiplier = std::max( multiplier, *layout.shadow_render_mul );
            }
            if( layout.voxel_distance ) {
                voxel = std::max( voxel.value_or( 0.f ), *layout.voxel_distance );
            }
            if( layout.shadow_replay_sha256 && limits.mode == fp3d_iris::shadow_culling::automatic ) {
                limits.mode = fp3d_iris::shadow_culling::disabled;
            }
        }
        limits.protected_radius = voxel.value_or( 160.f );
        limits.render_distance = unlimited ? 0.f : distance * multiplier;
        load_iris_noise( *selection.source, result );
        load_iris_custom_textures( *selection.source, result );
        load_iris_storage_buffers( *selection.source, result );
        result.needs_eye_brightness = std::any_of( result.stages.begin(), result.stages.end(),
        []( const auto &stage ) {
            return is_iris_hand_program( stage.program ) || stage.layout.uniforms.count( "eyeBrightness" ) != 0;
        } ) || std::any_of( result.properties.uniform_expressions.begin(),
        result.properties.uniform_expressions.end(), []( const auto &expression ) {
            return expression.second.expression.find( "eyeBrightness" ) != std::string::npos;
        } );
    }
    return result;
}
} // namespace

void set_iris_gpu_device( SDL_GPUDevice *device )
{
    std::set<std::string> features;
    if( device && ( SDL_GetGPUShaderFormats( device ) & SDL_GPU_SHADERFORMAT_DXIL ) ) {
        // DXIL-capable SDL GPU devices provide compute, storage buffers and
        // independent blending. Validate image type, format and usage on the
        // device here, then check each pack's exact resources in the graph.
        features = { "COMPUTE_SHADERS", "PER_BUFFER_BLENDING", "SSBO" };
        constexpr auto sampled_storage = SDL_GPU_TEXTUREUSAGE_SAMPLER |
                                         SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
        constexpr auto integer_storage = SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ |
                                         SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ |
                                         SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
        if( SDL_GPUTextureSupportsFormat( device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                          SDL_GPU_TEXTURETYPE_2D, sampled_storage ) &&
            SDL_GPUTextureSupportsFormat( device, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                          SDL_GPU_TEXTURETYPE_3D, sampled_storage ) &&
            SDL_GPUTextureSupportsFormat( device, SDL_GPU_TEXTUREFORMAT_R8_UINT,
                                          SDL_GPU_TEXTURETYPE_3D, integer_storage ) ) {
            features.insert( "CUSTOM_IMAGES" );
        }
    }
    // Capture properties on the device owner thread. Workers never need a
    // live device, even if the renderer is recreated during compilation.
    std::string key;
    if( device ) {
        const char *backend = SDL_GetGPUDeviceDriver( device );
        cache_field( key, backend ? backend : "" );
        cache_field( key, std::to_string( SDL_GetGPUShaderFormats( device ) ) );
#if defined(SDL_PROP_GPU_DEVICE_NAME_STRING)
        const auto properties = SDL_GetGPUDeviceProperties( device );
        for( const auto *name : { SDL_PROP_GPU_DEVICE_NAME_STRING, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING,
                                 SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING } ) {
            cache_field( key, properties ? SDL_GetStringProperty( properties, name, "" ) : "" );
        }
#endif
    }
    if( iris_device_features != features || iris_device_key != key ) {
        iris_device_key = std::move( key );
        iris_device_features = std::move( features );
        ++selection_revision;
    }
}

const iris_compile_state &poll_iris_compilation()
{
    const auto selection = selected_iris_pack();
    if( compile_state.revision != selection.revision ) {
        if( compile_job ) {
            compile_job->stop = true;
        }
        compile_state = {};
        compile_state.revision = selection.revision;
        if( selection.source ) {
            if( !selection.source->error.empty() ) {
                compile_state.diagnostics.push_back( selection.source->error );
            } else if( locate_iris_compiler().script.empty() ) {
                compile_state.diagnostics.emplace_back( "Cataclysm Iris compiler runtime is missing; reinstall the complete game package." );
            } else {
                compile_state.running = true;
            }
        }
    }
    if( compile_future.valid() && compile_future.wait_for( std::chrono::seconds( 0 ) ) ==
        std::future_status::ready ) {
        auto finished = compile_future.get();
        if( finished.revision == selection.revision && compile_state.running ) {
            compile_state = std::move( finished );
        }
        compile_job.reset();
    }
    if( compile_state.running && !compile_future.valid() ) {
        compile_job = std::make_shared<iris_compile_job>( selection.revision );
        const auto compiler = locate_iris_compiler();
        if( compiler.script.empty() ) {
            compile_job.reset();
            compile_state.running = false;
            compile_state.diagnostics.emplace_back( "Cataclysm Iris compiler runtime is missing." );
            return compile_state;
        }
        const auto cache = fs::u8path( PATH_INFO::user_dir() ) / "cache" / "iris" /
                           selection.source->path.filename();
        try {
            const auto gpu_fallback = selection.revision == dh_gpu_fallback_revision ?
                                      dh_gpu_fallback_reason : std::string{};
            compile_future = std::async( std::launch::async, [selection, cache, compiler, progress = compile_job,
        features = iris_device_features, device_key = iris_device_key, gpu_fallback] {
            try {
                // Both paths use the same selection snapshot. Hash its tools,
                // expanded sources and archive only once per background job.
                const auto &source = *selection.source;
                const auto archive_hash = source.path.extension() == ".zip" ?
                                          fp3d_iris::cache_file_sha256( source.path ) : std::string{};
                const auto identity = iris_fast_identity( source, compiler.python, compiler.script,
                                      compiler.dxc, features, device_key, archive_hash );
                std::string dh_fallback = gpu_fallback;
                if( selection.want_dh ) {
                    auto dh = compile_iris_sources( selection, cache / "dh-v1", compiler.python, compiler.script,
                                                     compiler.dxc, features, *progress, identity, archive_hash, true );
                    if( progress->stop || ( dh.dh_variant && !dh.stages.empty() && dh.diagnostics.empty() ) ) {
                        return dh;
                    }
                    dh_fallback = !dh.dh_fallback.empty() ? std::move( dh.dh_fallback ) :
                                  dh.diagnostics.empty() ? "No runnable DH stages" : dh.diagnostics.front();
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Cataclysm Iris DH compile fallback: %s",
                                 dh_fallback.c_str() );
                }
                auto ordinary = compile_iris_sources( selection, cache, compiler.python, compiler.script,
                                                       compiler.dxc, features, *progress, identity, archive_hash );
                ordinary.dh_fallback = std::move( dh_fallback );
                return ordinary;
            } catch( const std::exception &error ) {
                return iris_compile_state{ selection.revision, false, {}, { error.what() } };
            }
            } );
        } catch( const std::system_error &error ) {
            compile_job.reset();
            compile_state.running = false;
            compile_state.diagnostics.push_back( error.what() );
        }
    }
    return compile_state;
}

void stop_iris_compilation()
{
    if( compile_job ) {
        compile_job->stop = true;
    }
    if( compile_future.valid() ) {
        compile_future.wait();
        compile_future = {};
    }
    compile_job.reset();
    compile_state = {};
}

static void refresh_selected_pack()
{
    const auto iris = selected_iris_pack();
    poll_iris_compilation();
    if( iris.source ) {
        if( !iris.source->error.empty() ) {
            report = fp3d_ui::text( "Cataclysm Iris could not parse the shader pack: ", "Cataclysm Iris 无法解析当前光影包：" ) + iris.source->error;
        } else {
            report = fp3d_ui::text( "Cataclysm Iris loaded the shader pack and is awaiting pipeline validation. Using native 3D in the meantime.", "Cataclysm Iris 已读取当前光影包，等待管线验证。当前使用原生 3D 画面。" );
        }
    }
}

void request_reload()
{
    restore_choice();
    iris_original_pack.reset();
    ++selection_revision;
    report = fp3d_ui::text( "Shader packs refreshed. Changes apply when you return to the 3D world.", "已刷新光影包；返回 3D 世界后应用。" );
    refresh_selected_pack();
}

std::string selected()
{
    restore_choice();
    return choice;
}

bool choose( const std::string &id )
{
    const auto entries = scan();
    const auto found = std::find_if( entries.begin(), entries.end(), [&]( const entry &item ) {
        return item.id == id && item.compatible;
    } );
    if( found == entries.end() ) {
        report = fp3d_ui::text( "This shader pack format is not yet supported.", "该光影包格式暂不支持。" );
        return false;
    }
    iris_original_pack.reset();
    choice = id;
    ++selection_revision;
    report = id == "off" ? fp3d_ui::text( "Shaders are off. Native 3D resumes when you return to the game.", "光影已关闭，返回游戏后恢复原版 3D。" ) :
             fp3d_ui::text( "Shader pack selected. It applies when you return to the 3D world.", "已选择光影；返回 3D 世界后应用。" );
    refresh_selected_pack();
    if( !write_choice( fs::u8path( PATH_INFO::config_dir() ), id ) ) {
        report = fp3d_ui::text( "Shader pack selected, but the preference could not be saved.", "光影已选择，但偏好无法写入文件。" );
    }
    return true;
}

bool apply_iris_configuration( const fp3d_iris::shader_configuration &configuration )
{
    const auto iris = selected_iris_pack();
    if( !iris.source || !iris.source->error.empty() ) {
        return false;
    }
    const auto &settings = iris.source->settings;
    if( !configuration.profile.empty() && !settings.profiles.count( configuration.profile ) ) {
        return false;
    }
    for( const auto &[name, value] : configuration.overrides ) {
        const auto option = settings.options.find( name );
        if( option == settings.options.end() || !option->second.accepts( value ) ) {
            return false;
        }
    }
    if( configuration == iris.source->configuration && iris.source->configuration_warning.empty() ) {
        return true;
    }
    const auto path = iris_configuration_path();
    std::error_code ec;
    fs::create_directories( path.parent_path(), ec );
    if( ec || !write_to_file( path.u8string(), [&]( std::ostream &output ) {
        JsonOut writer( output );
        writer.start_object();
        writer.member( "profile", configuration.profile );
        writer.member( "overrides", configuration.overrides );
        writer.end_object();
    }, nullptr ) ) {
        return false;
    }
    ++selection_revision;
    poll_iris_compilation();
    return true;
}

float screen_brightness()
{
    return get_option<float>( "FP3D_IRIS_BRIGHTNESS" );
}

iris_load_progress loading_progress()
{
    restore_choice();
    if( choice == "off" ) {
        return {};
    }
    if( iris_gpu_frame_active() ) {
        return { iris_load_phase::ready, 0, 0, {} };
    }
    const auto &compiled = poll_iris_compilation();
    if( compiled.running ) {
        iris_load_progress progress;
        progress.phase = iris_load_phase::compiling;
        if( compile_job && compile_job->revision == compiled.revision ) {
            progress.completed = compile_job->completed.load();
            progress.total = compile_job->total.load();
        }
        return progress;
    }
    if( !compiled.diagnostics.empty() ) {
        return { iris_load_phase::failed, 0, 0, compiled.diagnostics.front() };
    }
    if( compiled.stages.empty() ) {
        return { iris_load_phase::failed, 0, 0, "No supported Iris stages" };
    }
    if( compiled.revision != iris_gpu_revision ) {
        return { iris_load_phase::gpu_setup, 0, 0, {} };
    }
    if( !iris_gpu_active ) {
        return { iris_load_phase::failed, 0, 0, iris_gpu_error };
    }
    return { iris_load_phase::ready, 0, 0, {} };
}

std::string loading_label( const iris_load_progress &progress )
{
    if( progress.phase == iris_load_phase::compiling ) {
        if( progress.total == 0 ) {
            return fp3d_ui::text( "Parsing the shader pack", "正在解析光影包" );
        }
        if( progress.completed < progress.total ) {
            return fp3d_ui::text( "Compiling shader program ", "正在编译光影程序 " ) + std::to_string( progress.completed ) + " / " +
                   std::to_string( progress.total );
        }
        return fp3d_ui::text( "Reading shader assets", "正在读取光影资源" );
    }
    return fp3d_ui::text( "Preparing shader GPU resources", "正在准备光影 GPU 资源" );
}

void fail_iris_load( const std::string &error )
{
    if( compile_job ) {
        compile_job->stop = true;
    }
    compile_state.running = false;
    compile_state.diagnostics.push_back( error );
    report_iris_gpu_frame( compile_state.revision, false, error );
}

bool iris_gpu_frame_active()
{
    return iris_gpu_active && iris_gpu_revision == selection_revision;
}

void request_ordinary_iris_after_dh_failure( std::uint64_t revision, std::string_view error )
{
    if( revision != selection_revision || revision != compile_state.revision ||
        !compile_state.dh_variant || error.empty() ) {
        return;
    }
    dh_gpu_fallback_reason = error;
    dh_gpu_fallback_revision = ++selection_revision;
    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Cataclysm Iris DH GPU fallback for %s: %s",
                 choice.c_str(), dh_gpu_fallback_reason.c_str() );
}

void report_iris_gpu_frame( std::uint64_t revision, bool used_iris, std::string_view error )
{
    if( iris_gpu_revision == revision && iris_gpu_active == used_iris && iris_gpu_error == error ) {
        return;
    }
    iris_gpu_revision = revision;
    iris_gpu_active = used_iris;
    iris_gpu_error = error;
    if( used_iris ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Cataclysm Iris submitted pack frame: %s (revision %llu)",
                     choice.c_str(), static_cast<unsigned long long>( revision ) );
    }
}

std::string status()
{
    const auto &iris = poll_iris_compilation();
    if( iris.running ) {
        if( iris.revision == dh_gpu_fallback_revision ) {
            return fp3d_ui::text( "Cataclysm Iris is preparing the standard pipeline for the selected shader pack.",
                                  "Cataclysm Iris 正在为当前光影包准备普通管线。" );
        }
        return fp3d_ui::text( "Cataclysm Iris is compiling in the background.", "Cataclysm Iris 正在后台编译。" );
    }
    if( !iris.stages.empty() || !iris.diagnostics.empty() || !iris.water_diagnostics.empty() ||
        !iris.unused_minecraft_programs.empty() || !iris.inactive_graphics_programs.empty() ||
        !iris.graphics_fallbacks.empty() || !iris.unavailable_optional_features.empty() ) {
        std::string summary = fp3d_ui::text( "Cataclysm Iris compiled ", "Cataclysm Iris 已编译 " ) + std::to_string( iris.stages.size() ) +
                              fp3d_ui::text( " stages. Blocking diagnostics: ", " 个阶段，阻塞诊断 " ) + std::to_string( iris.diagnostics.size() ) + fp3d_ui::text( ".", " 条。" );
        if( fp3d_horizons::selected_mode() == fp3d_horizons::mode::advanced ) {
            if( !get_option<bool>( "FP3D_HORIZONS_DH" ) ) {
                summary += fp3d_ui::text( "\nDistant Horizons integration is off.", "\nDH 联动未开启。" );
            } else if( !iris.dh_fallback.empty() ) {
                summary += iris.revision == dh_gpu_fallback_revision ?
                           fp3d_ui::text( "\nThe DH GPU pipeline failed. The selected pack will use its standard pipeline.\n",
                                          "\nDH GPU 管线失败，当前光影包将使用普通管线。\n" ) :
                           fp3d_ui::text( "\nDH compilation or interface validation failed. Using the standard Iris fallback.\n",
                                          "\nDH 编译或接口检查失败，使用普通 Iris 回退。\n" );
                summary += iris.dh_fallback.substr( 0, 230 );
            } else if( !iris.dh_variant ) {
                summary += iris.dh_terrain_detected || iris.dh_water_detected ?
                           fp3d_ui::text( "\nDH programs are incomplete. Using the standard Iris fallback.", "\nDH 程序不完整，使用普通 Iris 回退。" ) : fp3d_ui::text( "\nThe shader pack has no compatible DH programs. Using generic distant terrain.", "\n光影包未提供适用的 DH 程序，使用通用远景。" );
            } else if( iris.revision == iris_gpu_revision && !iris_gpu_active ) {
                summary += fp3d_ui::text( "\nThe DH pipeline fell back to native rendering.",
                                          "\nDH 管线已回退至默认渲染。" );
            } else if( iris.revision == dh_gpu_revision && ( dh_gpu_draws[0] || dh_gpu_draws[1] ) ) {
                summary += dh_gpu_draws[0] && dh_gpu_draws[1] ? fp3d_ui::text( "\nNative DH terrain and water passes ran.", "\n原生 DH 地形与水面已执行。" ) :
                           dh_gpu_draws[0] ? fp3d_ui::text( "\nNative DH terrain ran; water is awaiting validation.", "\n原生 DH 地形已执行，等待水面验证。" ) : fp3d_ui::text( "\nNative DH water ran; terrain is awaiting validation.", "\n原生 DH 水面已执行，等待地形验证。" );
                if( dh_gpu_draws[2] && get_option<bool>( "FP3D_HORIZONS_SHADOWS" ) ) {
                    summary += fp3d_ui::text( "\nThe native DH shadow pass ran.", "\n原生 DH 阴影已执行。" );
                }
                if( dh_gpu_depth_recorded ) {
                    summary += fp3d_ui::text( "\nSubmitted DH depth writes from terrain or water.",
                                              "\n已提交远景地形或水面的 DH 深度写入。" );
                }
                if( dh_gpu_depth_sampled ) {
                    summary += fp3d_ui::text( "\nSubmitted a post-processing pass that samples DH depth.",
                                              "\n已提交采样 DH 深度的后处理程序。" );
                }
            } else {
                summary += fp3d_ui::text( "\nDH programs are awaiting verification in a rendered scene.", "\nDH 程序等待场景绘制验证。" );
            }
        }
        if( !iris.graphics_fallbacks.empty() ) {
            summary += fp3d_ui::text( "\nPartially compatible. Configured ", "\n部分兼容，配置了 " ) + std::to_string( iris.graphics_fallbacks.size() ) + fp3d_ui::text( " feature fallbacks.", " 项功能回退。" );
        }
        if( iris.diagnostics.empty() && !iris.stages.empty() ) {
            if( iris.revision != iris_gpu_revision ) {
                summary += fp3d_ui::text( "\nWaiting for GPU pipeline validation in the game world.", "\n等待游戏场景的 GPU 管线验证。" );
            } else if( iris_gpu_active ) {
                summary += fp3d_ui::text( "\nIris submitted a scene frame to the GPU.", "\nIris 已向 GPU 提交场景帧。" );
            } else {
                summary += fp3d_ui::text( "\nThe Iris GPU pipeline fell back.", "\nIris GPU 管线已回退。" );
                if( !iris_gpu_error.empty() ) {
                    summary += "\n" + iris_gpu_error.substr( 0, 260 );
                }
            }
        }
        if( iris.missing_required_features ) {
            summary += fp3d_ui::text( "\nUsing native 3D rendering.", "\n当前使用原生 3D 画面。" );
            for( const auto &diagnostic : iris.diagnostics ) {
                summary += "\n" + diagnostic.substr( 0, 260 );
            }
        } else if( !iris.diagnostics.empty() ) {
            summary += "\n" + iris.diagnostics.front().substr( 0, 260 );
        }
        for( const auto &feature : iris.unavailable_optional_features ) {
            summary += fp3d_ui::text( "\nOptional feature not enabled: ", "\n未启用可选功能 " ) + feature;
        }
        if( !iris.water_diagnostics.empty() ) {
            summary += fp3d_ui::text( "\nThe water shader failed to compile. Using native water.\n", "\n水面程序编译失败，使用原生水面。\n" ) + iris.water_diagnostics.front().substr( 0, 260 );
        }
        for( const auto &program : iris.unused_minecraft_programs ) {
            summary += fp3d_ui::text( "\nNo corresponding CDDA draw data; skipped ", "\nCDDA 无对应绘制内容，未执行 " ) + program;
        }
        for( const auto &program : iris.inactive_graphics_programs ) {
            summary += fp3d_ui::text( "\nShader always discards fragments; skipped ", "\n光影程序始终丢弃片段，未执行 " ) + program;
        }
        for( const auto &[program, reason] : iris.graphics_fallbacks ) {
            summary += "\n" + program + "： " + reason;
        }
        return summary;
    }
    return report;
}

void report_dh_frame( std::uint64_t revision, const std::array<unsigned, 3> &draws,
                      bool depth_recorded, bool depth_sampled )
{
    if( dh_gpu_revision != revision ) {
        dh_gpu_revision = revision;
        dh_gpu_draws.fill( 0 );
        dh_gpu_depth_recorded = false;
        dh_gpu_depth_sampled = false;
    }
    static constexpr std::array<const char *, 3> programs{ "dh_terrain", "dh_water", "dh_shadow" };
    for( size_t i = 0; i < draws.size(); ++i ) {
        if( draws[i] && !dh_gpu_draws[i] ) {
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Cataclysm Iris submitted %s: %u batches", programs[i], draws[i] );
        }
        dh_gpu_draws[i] = std::max( dh_gpu_draws[i], draws[i] );
    }
    dh_gpu_depth_recorded |= depth_recorded;
    dh_gpu_depth_sampled |= depth_sampled;
}

} // namespace fp3d_shaderpacks
#endif
