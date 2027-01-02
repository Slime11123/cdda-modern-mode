#include "fp3d_fast.h"
#include "fp3d_net_channel.h"

#include <algorithm>
#include <cmath>

namespace fp3d_net
{
namespace
{
struct writer {
    std::string data;
    void put( std::uint64_t n, int width ) {
        for( int i = 0; i < width; ++i, n >>= 8 ) {
            data.push_back( static_cast<char>( n & 255 ) );
        }
    }
    void coordinate( double value ) {
        put( static_cast<std::uint64_t>( std::llround( value * 1024 ) ), 6 );
    }
    void speed( double value ) {
        put( std::llround( std::clamp( value * 128., -32767., 32767. ) ), 2 );
    }
};

struct reader {
    std::string_view data;
    std::uint64_t get( int n ) {
        std::uint64_t result = 0;
        for( int i = 0; i < n; ++i ) {
            result |= std::uint64_t( static_cast<unsigned char>( data[i] ) ) << ( 8 * i );
        }
        data.remove_prefix( n );
        return result;
    }
    std::int64_t number( int n ) {
        const auto v = static_cast<std::int64_t>( get( n ) );
        const auto sign = std::int64_t( 1 ) << ( 8 * n - 1 );
        return ( v ^ sign ) - sign;
    }
};
}

std::string encode_input( const held_motion &in )
{
    writer out;
    out.put( in.sequence, 8 );
    out.put( in.version, 8 );
    out.put( in.x + 1, 1 );
    out.put( in.y + 1, 1 );
    out.put( in.stance, 1 );
    out.put( ( in.brake ? 1 : 0 ) | ( in.auto_melee ? 2 : 0 ), 1 );
    out.put( std::llround( std::remainder( in.camera, 360. ) * 100 ), 2 );
    return out.data;
}

std::optional<held_motion> decode_input( std::string_view data )
{
    if( data.size() != 22 ) {
        return {};
    }
    reader r{ data };
    held_motion m;
    m.sequence = r.get( 8 );
    m.version = r.get( 8 );
    m.x = static_cast<int>( r.get( 1 ) ) - 1;
    m.y = static_cast<int>( r.get( 1 ) ) - 1;
    m.stance = r.get( 1 );
    const auto flags = r.get( 1 );
    m.brake = ( flags & 1 ) != 0;
    m.auto_melee = ( flags & 2 ) != 0;
    m.camera = r.number( 2 ) * .01;
    if( !m.sequence || m.x > 1 || m.y > 1 || m.stance > 1 || flags > 3 || std::abs( m.camera ) > 180 ) {
        return {};
    }
    return m;
}

std::string encode_motion( fast_kind type, const motion_batch &batch )
{
    writer out;
    if( type == fast_kind::players ) {
        if( batch.rows.size() > max_members ) {
            return {};
        }
        out.put( batch.ack, 8 );
        out.put( batch.version, 8 );
    }
    for( const auto &m : batch.rows ) {
        out.put( m.id, 8 );
        out.coordinate( m.x );
        out.coordinate( m.y );
        out.put( m.z, 1 );
        // Facing and travel direction are independent (e.g. moving backwards).
        // Two bits per axis preserve all eight directions plus stationary.
        const auto axis = []( double v ) { return v > 0 ? 1 : v < 0 ? 2 : 0; };
        const int travel = type == fast_kind::actors ? ( axis( m.vx ) << 1 ) | ( axis( m.vy ) << 3 ) : 0;
        out.put( travel | static_cast<int>( m.left ), 1 );
        if( type != fast_kind::actors ) {
            out.put( std::llround( std::remainder( m.heading, 360. ) * 100 ), 2 );
            out.speed( m.vx );
            out.speed( m.vy );
            if( type == fast_kind::players ) {
                out.put( m.posture, 2 );
            } else {
                out.put( m.pivot_x, 2 );
                out.put( m.pivot_y, 2 );
            }
        }
    }
    return out.data.size() > fast_limit ? std::string() : out.data;
}

std::optional<motion_batch> decode_motion( fast_kind type, std::string_view data )
{
    const bool players = type == fast_kind::players;
    const bool vehicles = type == fast_kind::vehicles;
    const size_t header = players ? 16 : 0;
    const size_t stride = players ? 30 : vehicles ? 32 : 22;
    if( ( !players && !vehicles && type != fast_kind::actors ) || data.size() <= header ||
        data.size() > fast_limit || ( data.size() - header ) % stride ||
        ( players && data.size() > header + max_members * stride ) ) {
        return {};
    }
    reader r{ data };
    motion_batch result;
    if( players ) {
        result.ack = r.get( 8 );
        result.version = r.get( 8 );
    }
    while( !r.data.empty() ) {
        motion m;
        m.id = r.get( 8 );
        m.x = r.number( 6 ) / 1024.;
        m.y = r.number( 6 ) / 1024.;
        m.z = r.number( 1 );
        const auto flags = r.get( 1 );
        m.left = ( flags & 1 ) != 0;
        if( type == fast_kind::actors ) {
            const int x = ( flags >> 1 ) & 3;
            const int y = ( flags >> 3 ) & 3;
            if( flags > 31 || x == 3 || y == 3 ) {
                return {};
            }
            m.vx = x == 2 ? -1 : x;
            m.vy = y == 2 ? -1 : y;
        } else if( flags > 1 ) {
            return {};
        }
        if( players || vehicles ) {
            m.heading = r.number( 2 ) * .01;
            m.vx = r.number( 2 ) / 128.;
            m.vy = r.number( 2 ) / 128.;
            if( players ) {
                m.posture = r.get( 2 );
            } else {
                m.pivot_x = r.number( 2 );
                m.pivot_y = r.number( 2 );
            }
        }
        if( !m.id || std::abs( m.x ) >= 1e9 || std::abs( m.y ) >= 1e9 ||
            std::abs( m.z ) > 32 || std::abs( m.heading ) > 180 ||
            std::abs( m.pivot_x ) > 512 || std::abs( m.pivot_y ) > 512 ) {
            return {};
        }
        result.rows.push_back( m );
    }
    return result;
}
}
