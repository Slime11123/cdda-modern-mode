#include "fp3d_net_channel.h"

#include <algorithm>
#include <utility>

#include <zlib.h>

namespace fp3d_net
{
namespace
{
constexpr size_t header = 20;
constexpr size_t queue_capacity = 4 * 1024 * 1024;
constexpr size_t queue_count = 128;
constexpr size_t control_bytes = 16384;

// Four complete character appearances can exceed one normal control message.
// Keep them on the same ordered stream as the subsequent position-only updates.
size_t payload_limit( kind type, bool large )
{
    return large ? channel::max_bytes :
           type == kind::poses ? channel::poses_payload_limit : control_bytes;
}

bool supported( kind type )
{
    return type >= kind::ping && type <= kind::mod_reply;
}

bool bulk( kind type )
{
    return type == kind::snapshot || type == kind::delta || type == kind::create ||
           type == kind::characters || type == kind::inventory || type == kind::creatures ||
           type == kind::save_preview || type == kind::mod_reply;
}

void put( std::string &s, std::uint32_t n )
{
    for( int shift = 24; shift >= 0; shift -= 8 ) {
        s.push_back( static_cast<char>( n >> shift ) );
    }
}

std::uint32_t get( std::string_view s, size_t offset )
{
    std::uint32_t n = 0;
    for( size_t i = 0; i < 4; ++i ) {
        n = n * 256 + static_cast<unsigned char>( s[offset + i] );
    }
    return n;
}
}

bool channel::enqueue( kind type, const std::string &data )
{
    const bool large = bulk( type );
    // Only unsent, adjacent held samples are replaceable. Never cross an action.
    if( type == kind::movement_sample && !sending[0].empty() &&
        sending[0].back().type == type && !sending[0].back().offset &&
        !data.empty() && data.size() <= control_bytes ) {
        const auto &tail = sending[0].back();
        queued -= tail.original ? tail.original : tail.size;
        sending[0].pop_back();
    }
    if( !supported( type ) || data.empty() || data.size() > payload_limit( type, large ) ||
        queued + data.size() > queue_capacity - ( large ? control_bytes : 0 ) ||
        sending[large].size() >= queue_count ) {
        return false;
    }
    transfer t;
    t.type = type;
    if( data.size() >= 512 ) {
        uLongf size = compressBound( data.size() );
        t.bytes.resize( size );
        if( compress2( reinterpret_cast<Bytef *>( t.bytes.data() ), &size,
                       reinterpret_cast<const Bytef *>( data.data() ), data.size(), Z_BEST_SPEED ) == Z_OK &&
            size < data.size() ) {
            t.bytes.resize( size );
            t.original = static_cast<std::uint32_t>( data.size() );
        }
    }
    if( !t.original ) {
        t.bytes = data;
    }
    t.size = static_cast<std::uint32_t>( t.bytes.size() );
    queued += data.size();
    sending[large].push_back( std::move( t ) );
    return true;
}

int channel::prompt_fragments() const
{
    if( sending[0].empty() ) {
        return 0;
    }
    const auto &front = sending[0].front();
    // A pose with HUD or equipment often spans more than one fragment.
    // Finish small updates now, leaving large appearance transfers to tick().
    const unsigned cap = front.type == kind::poses ? 3 : 1;
    if( ( front.type != kind::command && front.type != kind::movement_sample &&
          front.type != kind::interact && front.type != kind::poses && front.type != kind::pong ) ||
        front.size > cap * fragment_bytes ) {
        return 0;
    }
    const unsigned fragments = ( front.size - front.offset + fragment_bytes - 1 ) / fragment_bytes;
    return sending[1].empty() ? fragments : std::min( fragments, 4u - std::min( urgent_run, 4u ) );
}

std::string channel::next_packet()
{
    if( sending[0].empty() && sending[1].empty() ) {
        return {};
    }
    const bool large = sending[0].empty() || ( urgent_run >= 4 && !sending[1].empty() );
    urgent_run = large ? 0 : urgent_run + 1;
    auto &queue = sending[large];
    auto &t = queue.front();
    std::string packet = "MP4";
    packet.push_back( static_cast<char>( t.type ) );
    put( packet, ++tx );
    put( packet, t.original );
    put( packet, t.size );
    put( packet, t.offset );
    const auto count = std::min( fragment_bytes, t.bytes.size() - t.offset );
    packet.append( t.bytes, t.offset, count );
    t.offset += count;
    if( t.offset == t.size ) {
        queued -= t.original ? t.original : t.size;
        queue.pop_front();
    }
    stats.sent += packet.size();
    return packet;
}

bool channel::accept( std::string_view packet )
{
    if( packet.size() <= header || packet.size() > header + fragment_bytes ||
        packet.substr( 0, 3 ) != "MP4" || get( packet, 4 ) != rx + 1 ) {
        return false;
    }
    const auto type = static_cast<kind>( packet[3] );
    const auto original = get( packet, 8 );
    const auto size = get( packet, 12 );
    const auto offset = get( packet, 16 );
    const auto cap = payload_limit( type, bulk( type ) );
    if( !supported( type ) || size > cap || offset >= size ||
        ( original && ( original <= size || original > cap ) ) ||
        packet.size() - header != std::min<size_t>( fragment_bytes, size - offset ) ) {
        return false;
    }
    auto &t = incoming[bulk( type )];
    if( offset != t.bytes.size() || ( offset && ( t.type != type || t.size != size ||
            t.original != original ) ) ) {
        return false;
    }
    t.type = type;
    t.size = size;
    t.original = original;
    t.bytes.append( packet.substr( header ) );
    ++rx;
    stats.received += packet.size();
    last_seen = clock::now();
    if( t.bytes.size() < size ) {
        return true;
    }
    if( buffered + ( original ? original : size ) > queue_capacity || received.size() >= queue_count ) {
        return false;
    }
    std::string data;
    if( original ) {
        data.resize( original );
        uLongf length = original;
        uLong source = size;
        if( uncompress2( reinterpret_cast<Bytef *>( data.data() ), &length,
                         reinterpret_cast<const Bytef *>( t.bytes.data() ), &source ) != Z_OK ||
            length != original || source != size ) {
            return false;
        }
    } else {
        data = std::move( t.bytes );
    }
    t = {};
    if( type == kind::ping ) {
        return data.size() == 4 && enqueue( kind::pong, data );
    }
    if( type == kind::pong ) {
        if( data.size() != 4 ) {
            return false;
        }
        if( waiting_pong && get( data, 0 ) == ping_id ) {
            waiting_pong = false;
            latency = static_cast<int>( std::chrono::duration_cast<std::chrono::milliseconds>(
                                            last_seen - last_ping ).count() );
        }
        return true;
    }
    // Adjacent movement samples are complete held states. Preserve all other
    // messages as ordering barriers and never discard a map delta.
    if( type == kind::movement_sample && !received.empty() && received.back().type == type ) {
        buffered -= received.back().payload.size();
        received.pop_back();
    }
    buffered += data.size();
    received.push_back( { type, std::move( data ) } );
    return true;
}

std::optional<message> channel::receive( bool command_only )
{
    // A pre-step input poll must never skip an earlier interaction or menu action.
    if( received.empty() || ( command_only && received.front().type != kind::movement_sample &&
                              received.front().type != kind::command ) ) {
        return std::nullopt;
    }
    auto item = std::move( received.front() );
    received.pop_front();
    buffered -= item.payload.size();
    if( item.type == kind::movement_sample ) {
        item.type = kind::command;
    }
    return item;
}

std::string channel::probe( std::uint32_t sequence, bool report )
{
    std::string payload = report ? "MPC" : "MPD";
    put( payload, sequence );
    return payload;
}

void channel::record_probe( std::string_view bytes )
{
    if( bytes.size() != 7 || ( bytes.substr( 0, 3 ) != "MPD" && bytes.substr( 0, 3 ) != "MPC" ) ) {
        return;
    }
    const auto sequence = get( bytes, 3 );
    if( !sequence ) {
        return;
    }
    if( sequence > highest_probe ) {
        probe_window <<= sequence - highest_probe;
        highest_probe = sequence;
    }
    const auto age = highest_probe - sequence;
    if( age >= probe_window.size() ) {
        return;
    }
    if( bytes[2] == 'D' ) {
        probe_window.set( age );
    }
    // Allow four more transmissions for reordering. A reliable high-water
    // mark accounts for missing bursts, but never counts as a received probe.
    stats.datagrams = std::max( 0, static_cast<int>( std::min( highest_probe, 68u ) ) - 4 );
    stats.missing = stats.datagrams - static_cast<int>( ( probe_window >> 4 ).count() );
}

bool channel::heartbeat()
{
    const auto now = clock::now();
    if( now - last_seen >= std::chrono::seconds( 90 ) ) {
        return false;
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>( now - sampled ).count();
    if( ms >= 1000 ) {
        stats.up_bps = static_cast<int>( ( stats.sent - previous_sent ) * 1000 / ms );
        stats.down_bps = static_cast<int>( ( stats.received - previous_received ) * 1000 / ms );
        previous_sent = stats.sent;
        previous_received = stats.received;
        sampled = now;
    }
    if( now - last_ping >= std::chrono::seconds( 2 ) ) {
        // The providers are reliable streams. Count missed heartbeat deadlines
        // separately from underlying packet loss, which they do not expose.
        if( ping_id ) {
            stats.late += static_cast<int>( waiting_pong ) - static_cast<int>( delayed[sample_index] );
            delayed[sample_index] = waiting_pong;
            sample_index = ( sample_index + 1 ) % delayed.size();
            stats.probes = std::min( stats.probes + 1, static_cast<int>( delayed.size() ) );
            if( waiting_pong ) {
                latency = -1;
            }
        }
        waiting_pong = true;
        std::string payload;
        put( payload, ++ping_id );
        last_ping = now;
        return enqueue( kind::ping, payload );
    }
    return true;
}
}
