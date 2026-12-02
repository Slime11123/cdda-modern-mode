#pragma once
#ifndef CATA_SRC_FP3D_VRM_GLB_H
#define CATA_SRC_FP3D_VRM_GLB_H

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace fp3d_vrm::glb
{

inline constexpr std::size_t file_limit = 256 * 1024 * 1024;
inline constexpr std::size_t json_limit = 8 * 1024 * 1024;
inline constexpr std::size_t json_offset = 20;
inline constexpr std::uint32_t bin_chunk = 0x004e4942;

inline std::uint32_t read_u32( const std::string_view bytes, const std::size_t offset )
{
    const auto *data = reinterpret_cast<const unsigned char *>( bytes.data() + offset );
    return data[0] | std::uint32_t( data[1] ) << 8 | std::uint32_t( data[2] ) << 16 |
           std::uint32_t( data[3] ) << 24;
}

inline std::size_t checked_json_size( const std::string_view header, const std::size_t file_size )
{
    if( header.size() < json_offset || file_size < json_offset || file_size > file_limit ) {
        throw std::runtime_error( "VRM file is truncated or exceeds 256 MiB" );
    }
    const std::size_t size = read_u32( header, 12 );
    if( read_u32( header, 0 ) != 0x46546c67 || read_u32( header, 4 ) != 2 ||
        read_u32( header, 8 ) != file_size || read_u32( header, 16 ) != 0x4e4f534a ||
        size == 0 || size % 4 != 0 || size > json_limit || size > file_size - json_offset ) {
        throw std::runtime_error( "Invalid or oversized VRM GLB metadata" );
    }
    return size;
}

inline void check_json_depth( const std::string_view json )
{
    std::size_t depth = 0;
    bool in_string = false;
    bool escaped = false;
    for( const char value : json ) {
        if( in_string ) {
            if( escaped ) {
                escaped = false;
            } else if( value == '\\' ) {
                escaped = true;
            } else if( value == '"' ) {
                in_string = false;
            }
        } else if( value == '"' ) {
            in_string = true;
        } else if( value == '[' || value == '{' ) {
            if( ++depth > 128 ) {
                throw std::runtime_error( "VRM metadata exceeds the nesting limit" );
            }
        } else if( value == ']' || value == '}' ) {
            if( depth == 0 ) {
                throw std::runtime_error( "Invalid VRM JSON nesting" );
            }
            --depth;
        }
    }
    if( depth != 0 || in_string ) {
        throw std::runtime_error( "Incomplete VRM JSON" );
    }
}

} // namespace fp3d_vrm::glb

#endif // CATA_SRC_FP3D_VRM_GLB_H
