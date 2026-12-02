#pragma once
#ifndef CATA_SRC_FP3D_VRM_JSON_H
#define CATA_SRC_FP3D_VRM_JSON_H

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

#include "json.h"

namespace fp3d_vrm::detail
{

inline JsonObject object( const JsonObject &parent, const std::string_view key )
{
    const auto result = parent.get_object( key );
    result.allow_omitted_members();
    return result;
}

inline float number( const double value )
{
    if( !std::isfinite( value ) || std::abs( value ) > 1000000 ) {
        throw std::runtime_error( "Invalid numeric value in VRM extension" );
    }
    return static_cast<float>( value );
}

inline float field( const JsonObject &value, const std::string_view key, const float fallback )
{
    return number( value.get_float( key, fallback ) );
}

inline float nonnegative( const float value )
{
    if( value < 0 ) {
        throw std::runtime_error( "Negative VRM radius, strength or angle" );
    }
    return value;
}

inline float unit( const float value )
{
    if( value < 0 || value > 1 ) {
        throw std::runtime_error( "VRM weight is outside [0, 1]" );
    }
    return value;
}

inline std::uint32_t index( const int value, const std::size_t count )
{
    if( value < 0 || static_cast<std::size_t>( value ) >= count ) {
        throw std::runtime_error( "Invalid index in VRM extension" );
    }
    return value;
}

template<std::size_t N>
std::array<float, N> vector( const JsonObject &parent, const std::string_view key,
                             const std::array<float, N> &fallback = {} )
{
    if( !parent.has_member( key ) ) {
        return fallback;
    }
    const auto values = parent.get_array( key );
    if( values.size() != N ) {
        throw std::runtime_error( "Unexpected vector dimensions in VRM extension" );
    }
    std::array<float, N> result;
    for( std::size_t i = 0; i < N; ++i ) {
        result[i] = number( values.get_float( i ) );
    }
    return result;
}

template<typename F>
void items( const JsonObject &root, const std::string_view key, const std::size_t max, F read )
{
    if( !root.has_member( key ) ) {
        return;
    }
    const auto array = root.get_array( key );
    if( array.size() > max ) {
        throw std::runtime_error( "VRM extension array exceeds its item limit" );
    }
    for( const auto value : array ) {
        read( value );
    }
}

inline std::string small_string( const std::string &value )
{
    if( value.size() > 4096 ) {
        throw std::runtime_error( "VRM metadata string exceeds its size limit" );
    }
    return value;
}

} // namespace fp3d_vrm::detail

#endif // CATA_SRC_FP3D_VRM_JSON_H
