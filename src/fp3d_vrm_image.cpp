#include "fp3d_vrm_loader.h"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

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
} // namespace

image_rgba decode_model_image( const std::string_view bytes, const std::size_t budget )
{
    const bool png = bytes.size() >= 24 && bytes.substr( 0, 8 ) == "\x89PNG\r\n\x1a\n" &&
                     big_endian( bytes, 8, 4 ) == 13 && bytes.substr( 12, 4 ) == "IHDR";
    const bool jpg = bytes.size() >= 4 && bytes.substr( 0, 2 ) == "\xff\xd8";
    if( !png && !jpg ) {
        throw std::runtime_error( "VRM textures must be embedded PNG or JPEG images" );
    }
    const auto [width, height] = png ? dimensions{ big_endian( bytes, 16, 4 ),
                                 big_endian( bytes, 20, 4 ) } : jpg_dimensions( bytes );
    if( width == 0 || height == 0 || width > 4096 || height > 4096 ||
        std::size_t( width ) * height > budget / 4 ) {
        throw std::runtime_error( "VRM texture exceeds the dimension or decoded memory budget" );
    }

    const std::unique_ptr<SDL_IOStream, decltype( &SDL_CloseIO )> input(
        SDL_IOFromConstMem( bytes.data(), bytes.size() ), SDL_CloseIO );
    if( !input ) {
        throw std::runtime_error( "Could not open embedded VRM image in memory" );
    }
    const std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> decoded(
        png ? IMG_LoadPNG_IO( input.get() ) : IMG_LoadJPG_IO( input.get() ), SDL_DestroySurface );
    if( !decoded ) {
        throw std::runtime_error( std::string( png ? "Could not decode embedded VRM PNG: " :
                                               "Could not decode embedded VRM JPEG: " ) + SDL_GetError() );
    }
    if( decoded->w != static_cast<int>( width ) || decoded->h != static_cast<int>( height ) ) {
        throw std::runtime_error( "Decoded VRM image dimensions differ from the header" );
    }
    const std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> rgba(
        SDL_ConvertSurface( decoded.get(), SDL_PIXELFORMAT_RGBA32 ), SDL_DestroySurface );
    if( !rgba ) {
        throw std::runtime_error( "Could not convert embedded VRM image to RGBA" );
    }

    const std::size_t row_bytes = width * 4;
    image_rgba result{ width, height, std::vector<std::uint8_t>( row_bytes * height ) };
    for( std::size_t y = 0; y < height; ++y ) {
        std::memcpy( result.rgba.data() + y * row_bytes,
                     static_cast<const std::uint8_t *>( rgba->pixels ) + y * rgba->pitch, row_bytes );
    }
    return result;
}

} // namespace fp3d_vrm
