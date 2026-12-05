#include "fp3d_vrm_loader.h"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <utility>

namespace fp3d_vrm
{
namespace
{

using dimensions = std::pair<std::uint32_t, std::uint32_t>;

std::uint32_t big_endian( const std::string_view bytes, const std::size_t offset,
                          const std::size_t count )
{
    std::uint32_t result = 0;
    for( std::size_t i = 0; i < count; ++i ) {
        result = result << 8 | static_cast<unsigned char>( bytes[offset + i] );
    }
    return result;
}

dimensions jpg_dimensions( const std::string_view bytes )
{
    std::size_t offset = 2;
    while( offset < bytes.size() && static_cast<unsigned char>( bytes[offset] ) == 0xff ) {
        do {
            ++offset;
        } while( offset < bytes.size() && static_cast<unsigned char>( bytes[offset] ) == 0xff );
        if( offset == bytes.size() ) {
            break;
        }
        const auto marker = static_cast<unsigned char>( bytes[offset++] );
        if( marker == 0xd9 || marker == 0xda || bytes.size() - offset < 2 ) {
            break;
        }
        const auto length = big_endian( bytes, offset, 2 );
        if( length < 2 || length > bytes.size() - offset ) {
            break;
        }
        if( marker >= 0xc0 && marker <= 0xc2 && length >= 8 ) {
            return { big_endian( bytes, offset + 5, 2 ), big_endian( bytes, offset + 3, 2 ) };
        }
        offset += length;
    }
    throw std::runtime_error( "Invalid VRM JPEG image header" );
}
std::uint32_t little_endian( const std::string_view bytes, const std::size_t offset,
                             const std::size_t count )
{
    std::uint32_t result = 0;
    for( std::size_t i = count; i > 0; --i ) {
        result = result << 8 | static_cast<unsigned char>( bytes[offset + i - 1] );
    }
    return result;
}

dimensions bmp_dimensions( const std::string_view bytes )
{
    if( bytes.size() >= 26 ) {
        const auto header = little_endian( bytes, 14, 4 );
        if( header == 12 ) {
            return { little_endian( bytes, 18, 2 ), little_endian( bytes, 20, 2 ) };
        }
        if( header >= 40 && header <= bytes.size() - 14 ) {
            const auto height = little_endian( bytes, 22, 4 );
            return { little_endian( bytes, 18, 4 ), height > 0x7fffffff ? 0u - height : height };
        }
    }
    throw std::runtime_error( "Invalid BMP texture header" );
}

struct image_header {
    dimensions size;
    bool png;
    bool jpg;
    bool bmp;
};

constexpr std::uint32_t max_source_edge = 4096;
constexpr std::size_t max_source_rgba_bytes = std::size_t( max_source_edge ) * max_source_edge * 4;

image_header inspect_image( std::string_view bytes, bool external_pmx, bool tga )
{
    const bool png = bytes.size() >= 33 && bytes.substr( 0, 8 ) == "\x89PNG\r\n\x1a\n" &&
                     big_endian( bytes, 8, 4 ) == 13 && bytes.substr( 12, 4 ) == "IHDR";
    const bool jpg = bytes.size() >= 4 && bytes.substr( 0, 2 ) == "\xff\xd8";
    const bool bmp = external_pmx && bytes.size() >= 26 && bytes.substr( 0, 2 ) == "BM";
    tga = external_pmx && tga && bytes.size() >= 18;
    if( !png && !jpg && !bmp && !tga ) {
        throw std::runtime_error( "Unsupported model texture encoding" );
    }
    const auto [width, height] = png ? dimensions{ big_endian( bytes, 16, 4 ),
                                 big_endian( bytes, 20, 4 ) } : jpg ? jpg_dimensions( bytes ) :
                                 bmp ? bmp_dimensions( bytes ) :
                                 dimensions{ little_endian( bytes, 12, 2 ), little_endian( bytes, 14, 2 ) };
    if( width == 0 || height == 0 || width > max_source_edge || height > max_source_edge ) {
        throw std::runtime_error( "Model texture exceeds the dimension or decoded memory budget" );
    }
    return { { width, height }, png, jpg, bmp };
}

dimensions fit_image( dimensions size, std::uint32_t max_edge )
{
    const auto [width, height] = size;
    const auto longest = std::max( width, height );
    if( longest <= max_edge ) {
        return size;
    }
    return { std::max( 1u, width * max_edge / longest ), std::max( 1u, height * max_edge / longest ) };
}

image_rgba decode_image( std::string_view bytes, const image_header &header, std::size_t budget,
                         unsigned max_edge )
{
    const auto [width, height] = header.size;
    if( std::size_t( width ) * height > budget / 4 ) {
        throw std::runtime_error( "Model texture exceeds the dimension or decoded memory budget" );
    }

    const std::unique_ptr<SDL_IOStream, decltype( &SDL_CloseIO )> input(
        SDL_IOFromConstMem( bytes.data(), bytes.size() ), SDL_CloseIO );
    if( !input ) {
        throw std::runtime_error( "Could not open model texture in memory" );
    }
    // For 16-bit PNGs the bundled SDL_image path returns RGB48 with swapped sample bytes.
    // SDL's PNG loader reduces the channels to 8 bits in the correct byte order.
    const bool png16 = header.png && bytes[24] == 16;
    const std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> decoded(
        png16 ? SDL_LoadPNG_IO( input.get(), false ) : header.png ? IMG_LoadPNG_IO( input.get() ) :
        header.jpg ? IMG_LoadJPG_IO( input.get() ) : header.bmp ? SDL_LoadBMP_IO( input.get(), false ) :
        IMG_LoadTGA_IO( input.get() ), SDL_DestroySurface );
    if( !decoded ) {
        throw std::runtime_error( std::string( "Could not decode model texture: " ) + SDL_GetError() );
    }
    if( decoded->w != static_cast<int>( width ) || decoded->h != static_cast<int>( height ) ) {
        throw std::runtime_error( "Decoded texture dimensions differ from the header" );
    }
    std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> rgba(
        SDL_ConvertSurface( decoded.get(), SDL_PIXELFORMAT_RGBA32 ), SDL_DestroySurface );
    if( !rgba ) {
        throw std::runtime_error( "Could not convert model texture to RGBA" );
    }

    const auto [fitted_width, fitted_height] = fit_image( header.size, max_edge );
    if( fitted_width != width || fitted_height != height ) {
        rgba.reset( SDL_ScaleSurface( rgba.get(), fitted_width, fitted_height, SDL_SCALEMODE_LINEAR ) );
        if( !rgba ) {
            throw std::runtime_error( "Could not fit texture into the model memory budget" );
        }
    }
    const auto output_width = static_cast<std::uint32_t>( rgba->w );
    const auto output_height = static_cast<std::uint32_t>( rgba->h );
    const std::size_t row_bytes = output_width * 4;
    image_rgba result{ output_width, output_height, std::vector<std::uint8_t>( row_bytes * output_height ) };
    for( std::size_t y = 0; y < output_height; ++y ) {
        std::memcpy( result.rgba.data() + y * row_bytes,
                     static_cast<const std::uint8_t *>( rgba->pixels ) + y * rgba->pitch, row_bytes );
    }
    return result;
}
} // namespace

image_rgba decode_model_image( const std::string_view bytes, const std::size_t budget )
{
    return decode_image( bytes, inspect_image( bytes, false, false ), budget, max_source_edge );
}

std::vector<image_rgba> decode_model_images( const std::vector<std::string_view> &images,
        std::size_t budget )
{
    if( images.size() > budget / 4 ) {
        throw std::runtime_error( "VRM has too many images for the decoded memory budget" );
    }
    std::vector<image_header> headers;
    headers.reserve( images.size() );
    for( const auto bytes : images ) {
        headers.push_back( inspect_image( bytes, false, false ) );
    }
    const auto fits = [&]( std::uint32_t edge ) {
        auto remaining = budget / 4;
        for( const auto &header : headers ) {
            const auto [width, height] = fit_image( header.size, edge );
            const auto pixels = std::size_t( width ) * height;
            if( pixels > remaining ) {
                return false;
            }
            remaining -= pixels;
        }
        return true;
    };
    std::uint32_t low = 1;
    std::uint32_t high = max_source_edge;
    while( low < high ) {
        const auto middle = low + ( high - low + 1 ) / 2;
        if( fits( middle ) ) {
            low = middle;
        } else {
            high = middle - 1;
        }
    }
    std::vector<image_rgba> result;
    result.reserve( images.size() );
    for( std::size_t i = 0; i < images.size(); ++i ) {
        result.push_back( decode_image( images[i], headers[i], max_source_rgba_bytes, low ) );
    }
    return result;
}

image_rgba decode_pmx_image( const std::string_view bytes, unsigned max_edge, bool tga )
{
    return decode_image( bytes, inspect_image( bytes, true, tga ), max_source_rgba_bytes, max_edge );
}

} // namespace fp3d_vrm
