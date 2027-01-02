#pragma once

#include "fp3d_fast.h"
#include "fp3d_net_channel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace fp3d_net
{
// Same bounded display field in the direct roster, EOS peer stream and ready message.
inline std::string room_save_label( const std::string &value )
{
    std::string result;
    for( const char ch : value ) {
        if( result.size() >= 384 ) {
            break;
        }
        if( static_cast<unsigned char>( ch ) >= 32 && ch != 127 ) {
            result += ch;
        }
    }
    // Keep UTF-8 intact when applying the wire size limit.
    if( result.size() == 384 && value.size() > result.size() ) {
        while( !result.empty() && ( static_cast<unsigned char>( result.back() ) & 0xC0 ) == 0x80 ) {
            result.pop_back();
        }
        if( !result.empty() && static_cast<unsigned char>( result.back() ) >= 0xC0 ) {
            result.pop_back();
        }
    }
    return result;
}

// Transport-independent motion framing. The provider authenticates the peer
// and session before accepting a datagram. LAN's signed DU1 layout is unchanged.
namespace motion_link
{
using clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr size_t header_bytes = 8 + 8 + 8 + 2 + 1;

struct link {
    clock::time_point input_arrival{};
    std::uint64_t sent = 0, received = 0, echoed = 0;
    std::array<clock::time_point, 256> times{};
    std::deque<fp3d_net::fast_message> inbox;
    clock::time_point next{}, confirmed{}, arrival{}, sample = clock::now();
    int rtt = -1, frames = 0, hz = 0;
    clock::time_point last_pump{};
    int max_gap_ms = 0, pump_gap_ms = 0;
    std::uint64_t reliable_up = 0, reliable_down = 0;
    std::uint64_t up = 0, down = 0, old_up = 0, old_down = 0;
    int up_rate = 0, down_rate = 0;
    double jitter = 0;
    std::bitset<128> history;
    std::uint32_t checked_pong = 0;
    std::uint64_t slow_echo = 0;
    bool prefer_reliable = false;

    bool active() const {
        if( confirmed == clock::time_point{} ) {
            return false;
        }
        // Several unanswered motion samples need a faster failover than idle
        // probes, ideally before the simulation's 400 ms held-input timeout.
        const auto timeout = sent - echoed >= 5 ?
                             std::chrono::milliseconds( std::clamp( 2 * rtt + 4 * static_cast<int>( jitter ),
                                                     275, 1000 ) ) : std::chrono::milliseconds( 1400 );
        return clock::now() - confirmed < timeout;
    }

    // A slow but responsive motion channel never reaches the loss timeout.
    // Compare distinct heartbeat replies and fresh motion echoes, per peer.
    // Keep receiving and probing both ways, including during asymmetric recovery.
    void update_route( int reliable_ms, std::uint32_t pong, size_t pending ) {
        if( !pong || reliable_ms < 0 || pending > 65536 || !active() ||
            rtt <= 250 || reliable_ms + 100 >= rtt ) {
            checked_pong = pong;
            slow_echo = 0;
            prefer_reliable = false;
        } else if( checked_pong != pong ) {
            checked_pong = pong;
            if( !prefer_reliable ) {
                if( rtt >= 400 && reliable_ms <= 200 ) {
                    prefer_reliable = slow_echo && slow_echo != echoed;
                    slow_echo = echoed;
                } else {
                    slow_echo = 0;
                }
            }
        }
    }

    bool send_motion() const {
        return !prefer_reliable && active();
    }
};

inline void append_number( std::string &out, std::uint64_t n, int count = 8 )
{
    for( int i = 0; i < count; ++i, n >>= 8 ) {
        out.push_back( static_cast<char>( n & 255 ) );
    }
}

inline std::uint64_t read_number( std::string_view in, size_t at, int count = 8 )
{
    std::uint64_t v = 0;
    for( int i = 0; i < count; ++i ) {
        v |= std::uint64_t( static_cast<unsigned char>( in[at + i] ) ) << ( i * 8 );
    }
    return v;
}

inline bool allowed( bool sender_is_host, fast_kind type, std::string_view data )
{
    return type == fast_kind::pulse ? data.empty() :
           !data.empty() && data.size() <= fast_limit &&
           ( sender_is_host ? type >= fast_kind::players && type <= fast_kind::vehicles :
             type == fast_kind::input );
}

inline void append( std::string &wire, const link &f, fast_kind type, std::uint64_t tick,
                    const std::string &data, clock::time_point now )
{
    append_number( wire, f.sent + 1 );
    append_number( wire, tick );
    append_number( wire, f.received );
    append_number( wire, f.received ? std::min<std::int64_t>( 65535,
                   std::chrono::duration_cast<std::chrono::milliseconds>( now - f.arrival ).count() ) : 0, 2 );
    wire.push_back( static_cast<char>( type ) );
    wire += data;
}

inline void sent( link &f, fast_kind type, size_t wire_size, clock::time_point now )
{
    f.times[++f.sent % f.times.size()] = now;
    f.up += wire_size;
    f.frames += type == fast_kind::players;
    f.next = now + 220ms;
}

inline bool valid( const link &f, bool hosting, std::string_view wire )
{
    if( wire.size() < header_bytes || wire.size() > header_bytes + fast_limit ) {
        return false;
    }
    const auto seq = read_number( wire, 0 );
    const auto type = static_cast<fast_kind>( wire[header_bytes - 1] );
    return seq && ( seq > f.received || ( f.received - seq < f.history.size() &&
                    !f.history.test( f.received - seq ) ) ) && read_number( wire, 16 ) <= f.sent &&
           allowed( !hosting, type, wire.substr( header_bytes ) );
}

// Call only after validating the header and authenticating the entire packet.
inline void accept( link &f, std::string_view wire, size_t wire_size, clock::time_point now )
{
    const auto seq = read_number( wire, 0 );
    const auto tick = read_number( wire, 8 );
    const auto echo = read_number( wire, 16 );
    const auto type = static_cast<fast_kind>( wire[header_bytes - 1] );
    const auto data = wire.substr( header_bytes );
    f.down += wire_size;
    if( seq <= f.received ) {
        // A late sample only fills a loss gap. Never replay input or refresh liveness.
        f.history.set( f.received - seq );
        return;
    }
    f.history <<= std::min<std::uint64_t>( seq - f.received, f.history.size() );
    f.history.set( 0 );
    f.received = seq;
    f.arrival = now;
    if( echo > f.echoed && f.sent - echo < f.times.size() ) {
        f.echoed = echo;
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 now - f.times[echo % f.times.size()] ).count();
        if( elapsed < 1400 ) {
            const int sample = std::max( 0, static_cast<int>( elapsed ) -
                                         static_cast<int>( read_number( wire, 24, 2 ) ) );
            if( f.rtt >= 0 ) {
                f.jitter += ( std::abs( sample - f.rtt ) - f.jitter ) * .125;
            }
            f.rtt = f.rtt < 0 ? sample : ( 7 * f.rtt + sample + 4 ) / 8;
            f.confirmed = now;
        }
    }
    if( type == fast_kind::pulse || !f.active() ) {
        return;
    }
    f.frames += type == fast_kind::players;
    if( ( type == fast_kind::input || type == fast_kind::players ) && !f.inbox.empty() ) {
        f.inbox.erase( std::remove_if( f.inbox.begin(), f.inbox.end(), [type]( const auto &msg ) {
            return msg.type == type;
        } ), f.inbox.end() );
    }
    if( f.inbox.size() >= 32 ) {
        // Preserve the latest player correction and input acknowledgement
        // when a slow frame accumulates several batches of creature poses.
        const auto discard = std::find_if( f.inbox.begin(), f.inbox.end(), []( const auto &msg ) {
            return msg.type != fast_kind::players;
        } );
        if( discard != f.inbox.end() ) {
            f.inbox.erase( discard );
        } else {
            return;
        }
    }
    if( type == fast_kind::input ) {
        f.input_arrival = now;
    }
    f.inbox.push_back( { type, tick, std::string( data ) } );
}

inline std::optional<fast_message> receive( link &f, bool reliable_pending )
{
    if( reliable_pending ) {
        return {};
    }
    if( !f.active() || f.inbox.empty() ) {
        return {};
    }
    auto next = std::move( f.inbox.front() );
    f.inbox.pop_front();
    if( next.type == fast_kind::input && clock::now() - f.input_arrival >= 400ms ) {
        return {};
    }
    return next;
}

inline bool correction_ready( const link &f )
{
    return f.active() && std::any_of( f.inbox.begin(), f.inbox.end(), []( const auto &msg ) {
        return msg.type == fast_kind::players;
    } );
}

inline void sample_rates( link &f, clock::time_point now )
{
    if( f.last_pump != clock::time_point{} ) {
        const auto gap = std::chrono::duration_cast<std::chrono::milliseconds>( now - f.last_pump );
        f.max_gap_ms = std::max( f.max_gap_ms, static_cast<int>( gap.count() ) );
    }
    f.last_pump = now;
    if( now - f.sample >= 1s ) {
        f.pump_gap_ms = std::exchange( f.max_gap_ms, 0 );
        const double sec = std::chrono::duration<double>( now - f.sample ).count();
        f.up_rate = static_cast<int>( ( f.up + f.reliable_up - f.old_up ) / sec );
        f.down_rate = static_cast<int>( ( f.down + f.reliable_down - f.old_down ) / sec );
        f.old_up = f.up + f.reliable_up;
        f.old_down = f.down + f.reliable_down;
        f.hz = static_cast<int>( std::round( f.frames / sec ) );
        f.frames = 0;
        f.sample = now;
    }
}

inline void statistics( const link &f, traffic &data )
{
    data.hybrid = f.active();
    data.udp_rtt = f.rtt;
    data.prefer_reliable = data.hybrid && f.prefer_reliable;
    data.jitter = f.jitter;
    data.udp_bytes = f.up + f.down;
    data.wire_bytes = f.reliable_up + f.reliable_down + data.udp_bytes;
    data.up_bps = f.up_rate;
    data.down_bps = f.down_rate;
    const auto count = std::min<std::uint64_t>( f.received, f.history.size() );
    // Leave a short reorder grace window out of the loss estimate.
    constexpr size_t grace = 4;
    data.loss = count > grace ? 100. * ( count - grace - ( f.history >> grace ).count() ) /
                ( count - grace ) : 0;
    data.sync_hz = f.hz;
    data.pump_gap_ms = f.pump_gap_ms;
}
} // namespace motion_link
} // namespace fp3d_net
