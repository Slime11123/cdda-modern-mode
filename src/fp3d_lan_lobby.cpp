#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <mstcpip.h>
#endif
#include "fp3d_lan_lobby.h"
#include "fp3d_identity.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <charconv>
#include <chrono>
#include <string_view>
#include <utility>

namespace fp3d_lan
{
namespace
{
constexpr std::string_view discovery_query = "CDDA-MODERN-LAN-3?                                                   ";
constexpr std::string_view discovery_reply = "CDDA-MODERN-LAN-3!";
bool decimal( std::string_view input, unsigned &result )
{
    if( input.empty() ) {
        return false;
    }
    const auto parsed = std::from_chars( input.data(), input.data() + input.size(), result );
    return parsed.ec == std::errc() && parsed.ptr == input.data() + input.size();
}
}
std::optional<endpoint> parse_endpoint( const std::string &address )
{
    const auto colon = address.find( ':' );
    const std::string_view ip( address.data(), colon == std::string::npos ? address.size() : colon );
    unsigned port = default_port;
    if( colon != std::string::npos &&
        ( !decimal( std::string_view( address ).substr( colon + 1 ), port ) ||
          port < 1 || port > 65535 ) ) {
        return std::nullopt;
    }
    std::array<unsigned, 4> bytes{};
    auto tail = ip;
    for( size_t i = 0; i < bytes.size(); ++i ) {
        const auto dot = tail.find( '.' );
        if( ( dot == std::string_view::npos ) != ( i == bytes.size() - 1 ) ||
            !decimal( tail.substr( 0, dot ), bytes[i] ) || bytes[i] > 255 ) {
            return std::nullopt;
        }
        if( dot != std::string_view::npos ) {
            tail.remove_prefix( dot + 1 );
        }
    }
    if( bytes[0] == 0 || bytes[0] >= 224 ) {
        return std::nullopt;
    }
    return endpoint{ std::to_string( bytes[0] ) + "." + std::to_string( bytes[1] ) + "." +
                     std::to_string( bytes[2] ) + "." + std::to_string( bytes[3] ),
                     static_cast<std::uint16_t>( port ) };
}

std::optional<endpoint> parse_server( const std::string &input, int port )
{
    // Accept pasted forwarding endpoints. Only the host and port are used,
    // never a URL path, credentials or a query string.
    const auto first = input.find_first_not_of( " \t\r\n" );
    if( first == std::string::npos ) {
        return {};
    }
    auto address = input.substr( first, input.find_last_not_of( " \t\r\n" ) - first + 1 );
    for( const std::string_view prefix : { "tcp://", "http://", "https://" } ) {
        if( address.compare( 0, prefix.size(), prefix ) == 0 ) {
            address.erase( 0, prefix.size() );
            break;
        }
    }
    if( !address.empty() && address.back() == '/' ) {
        address.pop_back();
    }
    const auto colon = address.find( ':' );
    if( colon != std::string::npos ) {
        unsigned parsed = 0;
        if( !decimal( std::string_view( address ).substr( colon + 1 ), parsed ) ||
            !parsed || parsed > 65535 ) {
            return {};
        }
        port = static_cast<int>( parsed );
    }
    const auto name = address.substr( 0, colon );
    if( port < 1 || port > 65535 || name.empty() || name.size() > 253 ) {
        return {};
    }
    if( const auto ip = parse_endpoint( name + ":" + std::to_string( port ) ) ) {
        return ip;
    }
    bool letter = false;
    size_t label = 0;
    char previous = 0;
    for( const char c : name ) {
        if( c == '.' ) {
            if( !label || previous == '-' ) {
                return {};
            }
            label = 0;
        } else {
            const bool alpha = ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' );
            letter |= alpha;
            if( !( alpha || ( c >= '0' && c <= '9' ) || ( c == '-' && label ) ) || ++label > 63 ) {
                return {};
            }
        }
        previous = c;
    }
    if( !letter || !label || previous == '-' ) {
        return {};
    }
    return endpoint{ name, static_cast<std::uint16_t>( port ) };
}

// Keep the LAN-3 port + display label format, including for older browsers.
// Only the host's published roster counts, never sockets awaiting authentication.
std::string discovery_response( const fp3d_eos::lobby_view &lobby )
{
    unsigned port = 0;
    if( lobby.members.empty() || lobby.members.size() > fp3d_net::max_members ||
        !decimal( lobby.code, port ) || !port || port > 65535 ) {
        return {};
    }
    const std::string prefix = std::string( discovery_reply ) + std::to_string( port ) + "\t[" +
                               std::to_string( lobby.members.size() ) + "/" +
                               std::to_string( fp3d_net::max_members ) + "] ";
    const auto &name = lobby.members.front().name;
    // Never amplify the discovery request or split a UTF-8 nickname.
    return prefix + ( !name.empty() && prefix.size() + name.size() <= discovery_query.size() ?
                      name : "CDDA" );
}

using namespace fp3d_eos;
#if defined(_WIN32)
namespace
{
using clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr size_t limit = 8192;
constexpr size_t capacity = fp3d_net::max_members - 1;
constexpr std::string_view challenge = "CDDA-CHALLENGE-3";
constexpr std::string_view hello = "CDDA-LAN-3";
constexpr std::string_view room_frame = "CDDA-ROOM-3";
std::filesystem::path identity_directory;
fp3d_identity::credential local;

using fp3d_net::fast_kind;
using fallback = fp3d_net::traffic::fallback;
udp_options options;
SOCKET realtime_fd = INVALID_SOCKET;
struct fast_link {
    // Populated once by the game thread before registration. The reader
    // never accesses lobby members, game objects or our signing credential.
    std::string connection, sender, incoming_prefix;
    bool hosting = false;
    std::mutex lock;
    clock::time_point input_arrival{};
    sockaddr_in target{};
    std::uint64_t sent = 0, received = 0, echoed = 0;
    std::array<clock::time_point, 256> times{};
    std::deque<fp3d_net::fast_message> inbox;
    clock::time_point next{}, confirmed{}, arrival{}, sample = clock::now();
    int rtt = -1, frames = 0, hz = 0;
    std::uint64_t tcp_up = 0, tcp_down = 0;
    std::uint64_t up = 0, down = 0, old_up = 0, old_down = 0;
    int up_rate = 0, down_rate = 0;
    double jitter = 0;
    std::bitset<128> history;
    bool active() const {
        if( confirmed == clock::time_point{} ) {
            return false;
        }
        // Several unanswered motion samples need a faster failover than idle
        // probes, ideally before the simulation's 400 ms held-input timeout.
        const auto timeout = sent - echoed >= 5 ?
                             std::chrono::milliseconds( std::clamp( 2 * rtt + 4 * static_cast<int>( jitter ),
                                                     275, 1000 ) ) : 1400ms;
        return clock::now() - confirmed < timeout;
    }
};
struct peer {
    std::shared_ptr<fast_link> fast = std::make_shared<fast_link>();
    SOCKET socket = INVALID_SOCKET;
    std::string in;
    std::string out;
    std::string name;
    std::string player;
    std::string connection;
    std::string nonce;
    bool rejecting = false;
    bool kicking = false;
    std::uint64_t sequence = 0;
    clock::time_point deadline;
    fp3d_net::channel channel;
    clock::time_point next_tcp_sample{};
    std::optional<std::uint32_t> retransmitted;
    std::uint32_t timeouts = 0;
};
lobby_view state;
SOCKET listener = INVALID_SOCKET;
SOCKET discovery_server = INVALID_SOCKET;
SOCKET discovery_client = INVALID_SOCKET;
constexpr std::uint16_t discovery_port = 27581;
struct subnet {
    std::uint32_t ip;
    std::uint32_t mask;
};
std::vector<subnet> subnets;
struct seen_room {
    discovered_room room;
    clock::time_point expires;
};
std::vector<seen_room> seen;
clock::time_point next_probe;
clock::time_point next_reply;
std::array<peer, capacity> guests;
peer host;
bool online = false;
bool joining = false;
std::string requested;
std::string local_addresses;
struct resolution {
    std::atomic<bool> done{ false };
    in_addr address{};
};
std::shared_ptr<resolution> tcp_dns, udp_dns;
std::uint16_t pending_port = 0;
fallback unavailable = fallback::none;

std::shared_ptr<resolution> resolve( const std::string &name )
{
    auto result = std::make_shared<resolution>();
    if( InetPtonA( AF_INET, name.c_str(), &result->address ) == 1 ) {
        result->done = true;
        return result;
    }
    // DNS can stall for seconds. A cancelled attempt owns no lobby or socket state.
    static std::atomic<int> workers{ 0 };
    if( workers >= 4 ) {
        result->done = true;
        return result;
    }
    ++workers;
    try {
        std::thread( [name, result] {
            WSADATA wsa{};
            if( WSAStartup( MAKEWORD( 2, 2 ), &wsa ) == 0 ) {
                addrinfo hints{}, *list = nullptr;
                hints.ai_family = AF_INET;
                if( !getaddrinfo( name.c_str(), nullptr, &hints, &list ) ) {
                    for( auto *p = list; p; p = p->ai_next ) {
                        const auto ip = reinterpret_cast<const sockaddr_in *>( p->ai_addr )->sin_addr;
                        const auto first = ntohl( ip.s_addr ) >> 24;
                        if( first && first < 224 ) {
                            result->address = ip;
                            break;
                        }
                    }
                    freeaddrinfo( list );
                }
                WSACleanup();
            }
            --workers;
            result->done = true;
        } ).detach();
    } catch( const std::system_error & ) {
        --workers;
        result->done = true;
    }
    return result;
}

bool initialize()
{
    if( !online ) {
        WSADATA data{};
        online = WSAStartup( MAKEWORD( 2, 2 ), &data ) == 0;
    }
    return online;
}
void close_socket( SOCKET &socket )
{
    if( socket != INVALID_SOCKET ) {
        closesocket( socket );
        socket = INVALID_SOCKET;
    }
}
void close_peer( peer &p )
{
    close_socket( p.socket );
    p = {};
}
bool nonblocking( SOCKET fd )
{
    u_long on = 1;
    return ioctlsocket( fd, FIONBIO, &on ) == 0;
}
bool blocked()
{
    return WSAGetLastError() == WSAEWOULDBLOCK;
}
std::string safe_field( const std::string &value )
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
// Authenticate every fragment against the negotiated session, socket and direction.
std::string transcript( const peer &p, const std::string &packet, bool from_host )
{
    return ( from_host ? "host:" : "guest:" ) + state.session_id + p.connection + p.nonce + packet;
}

bool realtime_socket( SOCKET fd )
{
    const int enabled = 1;
    setsockopt( fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>( &enabled ),
                sizeof( enabled ) );
    return nonblocking( fd );
}

// SIO_TCP_INFO is a runtime capability. The SDK hides its declarations
// when targeting Windows versions older than Windows 10 RS2.
static void sample_tcp( peer &p )
{
    const auto now = clock::now();
    if( now < p.next_tcp_sample ) {
        return;
    }
    p.next_tcp_sample = now + 1s;
#if defined(SIO_TCP_INFO)
    constexpr DWORD code = SIO_TCP_INFO;
    TCP_INFO_v0 info{};
#else
    constexpr DWORD code = _WSAIORW( IOC_VENDOR, 39 );
    struct tcp_info_v0 {
        ULONG state, mss;
        ULONG64 connection_ms;
        BOOLEAN timestamps;
        ULONG rtt, min_rtt, in_flight, cwnd, send_window, receive_window, buffer;
        ULONG64 bytes_out, bytes_in;
        ULONG reordered, BytesRetrans, fast_retrans, duplicate_acks, TimeoutEpisodes;
        UCHAR syn_retrans;
    } info{};
#endif
    DWORD version = 0;
    DWORD size = 0;
    if( WSAIoctl( p.socket, code, &version, sizeof( version ), &info, sizeof( info ),
                  &size, nullptr, nullptr ) == 0 && size >= sizeof( info ) ) {
        p.retransmitted = info.BytesRetrans;
        p.timeouts = info.TimeoutEpisodes;
    } else {
        p.retransmitted.reset();
    }
}

bool flush_output( peer &p )
{
    if( !p.out.empty() ) {
        const int n = send( p.socket, p.out.data(), static_cast<int>( p.out.size() ), 0 );
        if( n > 0 ) {
            p.fast->tcp_up += n;
            p.out.erase( 0, n );
        } else if( n == 0 || !blocked() ) {
            return false;
        }
    }
    return true;
}

bool encode_fragments( peer &p, int budget, bool drain = false )
{
    constexpr char digits[] = "0123456789abcdef";
    for( int i = 0; i < budget; ++i ) {
        // A full encoded fragment is almost 2 KiB. A slow render loop
        // used to strand most of the eight-fragment budget behind a single
        // half-buffer of output. Drain bounded batches on writable sockets.
        // Stop at a partial write and never restart or reorder a fragment.
        if( p.out.size() > limit / 2 ) {
            if( !drain ) {
                break;
            }
            if( !flush_output( p ) ) {
                return false;
            }
            if( !p.out.empty() ) {
                break;
            }
        }
        const auto packet = p.channel.next_packet();
        if( packet.empty() ) {
            break;
        }
        const auto proof = local.sign( transcript( p, packet, state.host ) );
        if( proof.empty() ) {
            return false;
        }
        p.out += "G4:" + proof + ":";
        for( unsigned char byte : packet ) {
            p.out += digits[byte >> 4];
            p.out += digits[byte & 15];
        }
        p.out += '\n';
    }
    return true;
}

// Input, pose replies and heartbeat replies can be produced just after
// tick(). Write once now, retaining any partial nonblocking write for tick().
bool flush_control( peer &p )
{
    const int budget = p.channel.prompt_fragments();
    return !p.out.empty() || !budget || ( encode_fragments( p, budget ) && flush_output( p ) );
}

bool send_fragments( peer &p )
{
    sample_tcp( p );
    auto &f = *p.fast;
    const auto now = clock::now();
    if( now - f.sample >= 1s ) {
        std::lock_guard<std::mutex> guard( f.lock );
        const double sec = std::chrono::duration<double>( now - f.sample ).count();
        f.up_rate = static_cast<int>( ( f.up + f.tcp_up - f.old_up ) / sec );
        f.down_rate = static_cast<int>( ( f.down + f.tcp_down - f.old_down ) / sec );
        f.old_up = f.up + f.tcp_up;
        f.old_down = f.down + f.tcp_down;
        f.hz = static_cast<int>( std::round( f.frames / sec ) );
        f.frames = 0;
        f.sample = now;
    }
    if( !p.channel.heartbeat() ) {
        return false;
    }
    return encode_fragments( p, 8, true );
}

bool read_fragment( peer &p, const std::string &frame )
{
    constexpr std::string_view digits = "0123456789abcdef";
    constexpr size_t prefix = 3 + 128 + 1;
    if( frame.size() <= prefix || frame.size() > prefix + 2 * ( fp3d_net::channel::fragment_bytes + 20 ) ||
        frame.compare( 0, 3, "G4:" ) != 0 || frame[prefix - 1] != ':' || frame.size() % 2 != 0 ) {
        return false;
    }
    std::string packet;
    for( size_t i = prefix; i < frame.size(); i += 2 ) {
        const auto high = digits.find( frame[i] );
        const auto low = digits.find( frame[i + 1] );
        if( high == digits.npos || low == digits.npos ) {
            return false;
        }
        packet += static_cast<char>( high * 16 + low );
    }
    return fp3d_identity::verify( p.player, transcript( p, packet, !state.host ),
                                  std::string_view( frame ).substr( 3, 128 ) ) && p.channel.accept( packet );
}

peer *find_peer( const std::string &connection )
{
    if( connection.empty() || state.code.empty() ) {
        return nullptr;
    }
    if( state.host ) {
        for( auto &p : guests ) {
            if( !p.name.empty() && p.connection == connection ) {
                return &p;
            }
        }
    } else if( !state.members.empty() && state.members.front().connection_id == connection ) {
        return &host;
    }
    return nullptr;
}

bool exchange( peer &p )
{
    if( !flush_output( p ) ) {
        return false;
    }
    // Leave room for a partial frame from the previous poll.
    char buf[limit];
    if( p.in.size() >= limit ) {
        return false;
    }
    const int n = recv( p.socket, buf, static_cast<int>( limit - p.in.size() ), 0 );
    if( n > 0 ) {
        p.fast->tcp_down += n;
        p.in.append( buf, n );
        return p.in.size() <= limit;
    }
    return n == SOCKET_ERROR && blocked();
}
bool line( peer &p, std::string &result )
{
    const auto pos = p.in.find( '\n' );
    if( pos == std::string::npos ) {
        return false;
    }
    result = p.in.substr( 0, pos );
    p.in.erase( 0, pos + 1 );
    return true;
}
std::string interfaces( std::uint16_t port )
{
    subnets.clear();
    ULONG bytes = 0;
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    if( GetAdaptersAddresses( AF_INET, flags, nullptr, nullptr, &bytes ) != ERROR_BUFFER_OVERFLOW ||
        bytes > 1024 * 1024 ) {
        return {};
    }
    std::vector<IP_ADAPTER_ADDRESSES> storage( ( bytes + sizeof( IP_ADAPTER_ADDRESSES ) - 1 ) /
            sizeof( IP_ADAPTER_ADDRESSES ) );
    if( GetAdaptersAddresses( AF_INET, flags, nullptr, storage.data(), &bytes ) != NO_ERROR ) {
        return {};
    }
    std::string output;
    for( auto *a = storage.data(); a && output.size() < 280; a = a->Next ) {
        if( a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->OperStatus != IfOperStatusUp ) {
            continue;
        }
        for( auto *u = a->FirstUnicastAddress; u && output.size() < 280; u = u->Next ) {
            const auto *sa = u->Address.lpSockaddr;
            char ip[INET_ADDRSTRLEN]{};
            if( sa && sa->sa_family == AF_INET &&
                InetNtopA( AF_INET, &reinterpret_cast<const sockaddr_in *>( sa )->sin_addr,
                           ip, sizeof( ip ) ) ) {
                if( !output.empty() ) {
                    output += "\n";
                }
                output += std::string( ip ) + ":" + std::to_string( port );
                const unsigned prefix = u->OnLinkPrefixLength;
                if( prefix > 0 && prefix <= 32 ) {
                    subnets.push_back( { ntohl( reinterpret_cast<const sockaddr_in *>( sa )->sin_addr.s_addr ),
                                         ~std::uint32_t( 0 ) << ( 32 - prefix ) } );
                }
            }
        }
    }
    return output;
}

SOCKET udp_socket( std::uint16_t port, bool broadcast )
{
    SOCKET fd = socket( AF_INET, SOCK_DGRAM, IPPROTO_UDP );
    if( fd == INVALID_SOCKET ) {
        return fd;
    }
    const BOOL enabled = TRUE;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons( port );
    if( !nonblocking( fd ) ||
        setsockopt( fd, SOL_SOCKET, broadcast ? SO_BROADCAST : SO_EXCLUSIVEADDRUSE,
                    reinterpret_cast<const char *>( &enabled ), sizeof( enabled ) ) != 0 ||
        bind( fd, reinterpret_cast<const sockaddr *>( &address ), sizeof( address ) ) != 0 ) {
        close_socket( fd );
    }
    return fd;
}

void discovery_tick()
{
    const auto now = clock::now();
    if( discovery_server != INVALID_SOCKET && state.host ) {
        for( int i = 0; i < 8; ++i ) {
            sockaddr_in from{};
            int len = sizeof( from );
            char buffer[192];
            const int n = recvfrom( discovery_server, buffer, sizeof( buffer ), 0,
                                    reinterpret_cast<sockaddr *>( &from ), &len );
            if( n == SOCKET_ERROR ) {
                break;
            }
            const std::uint32_t sender = ntohl( from.sin_addr.s_addr );
            const bool local = ( sender >> 24 ) == 127 ||
                               std::any_of( subnets.begin(), subnets.end(), [&]( const subnet &net ) {
                return ( sender & net.mask ) == ( net.ip & net.mask );
            } );
            if( !local || now < next_reply || std::string_view( buffer, n ) != discovery_query ) {
                continue;
            }
            const auto reply = discovery_response( state );
            if( reply.empty() ) {
                continue;
            }
            sendto( discovery_server, reply.data(), static_cast<int>( reply.size() ), 0,
                    reinterpret_cast<const sockaddr *>( &from ), sizeof( from ) );
            next_reply = now + 100ms;
        }
    }
    if( discovery_client == INVALID_SOCKET ) {
        return;
    }
    if( now >= next_probe ) {
        const auto probe = []( std::uint32_t ip ) {
            sockaddr_in to{};
            to.sin_family = AF_INET;
            to.sin_port = htons( discovery_port );
            to.sin_addr.s_addr = htonl( ip );
            sendto( discovery_client, discovery_query.data(), static_cast<int>( discovery_query.size() ),
                    0, reinterpret_cast<const sockaddr *>( &to ), sizeof( to ) );
        };
        // Directed broadcasts also reach interfaces that are not the default route.
        for( const auto &net : subnets ) {
            if( net.mask < 0xfffffffeu ) {
                probe( net.ip | ~net.mask );
            }
        }
        probe( INADDR_BROADCAST );
        probe( INADDR_LOOPBACK );
        next_probe = now + 2s;
    }
    for( int i = 0; i < 16; ++i ) {
        sockaddr_in from{};
        int len = sizeof( from );
        char buffer[192];
        const int n = recvfrom( discovery_client, buffer, sizeof( buffer ), 0,
                                reinterpret_cast<sockaddr *>( &from ), &len );
        if( n == SOCKET_ERROR ) {
            break;
        }
        const std::string_view reply( buffer, n );
        if( reply.substr( 0, discovery_reply.size() ) != discovery_reply ||
            ntohs( from.sin_port ) != discovery_port ) {
            continue;
        }
        const std::uint32_t sender = ntohl( from.sin_addr.s_addr );
        if( ( sender >> 24 ) != 127 &&
            std::none_of( subnets.begin(), subnets.end(), [&]( const subnet &net ) {
            return ( sender & net.mask ) == ( net.ip & net.mask );
        } ) ) {
            continue;
        }
        const auto info = reply.substr( discovery_reply.size() );
        const auto tab = info.find( '	' );
        unsigned port = 0;
        char ip[INET_ADDRSTRLEN]{};
        if( tab == std::string_view::npos || !decimal( info.substr( 0, tab ), port ) ||
            !port || port > 65535 ||
            !InetNtopA( AF_INET, &from.sin_addr, ip, sizeof( ip ) ) ) {
            continue;
        }
        auto name = normalize_name( std::string( info.substr( tab + 1 ) ) );
        if( name.empty() ) {
            continue;
        }
        auto address = std::string( ip ) + ":" + std::to_string( port );
        auto found = std::find_if( seen.begin(), seen.end(), [&]( const seen_room &entry ) {
            return entry.room.address == address;
        } );
        if( found != seen.end() ) {
            found->room.host = std::move( name );
            found->expires = now + 6s;
        } else if( seen.size() < 64 ) {
            seen.push_back( { { std::move( address ), std::move( name ) }, now + 6s } );
        }
    }
    seen.erase( std::remove_if( seen.begin(), seen.end(), [&]( const seen_room &entry ) {
        return entry.expires <= now;
    } ), seen.end() );
}

std::vector<std::string> fields( const std::string &message )
{
    std::vector<std::string> result;
    size_t start = 0;
    while( result.size() < 6 + 3 * ( capacity + 1 ) ) {
        const auto end = message.find( '\t', start );
        result.push_back( message.substr( start, end - start ) );
        if( end == message.npos ) {
            return result;
        }
        start = end + 1;
    }
    return {};
}

std::string challenge_for( const peer &guest )
{
    return std::string( challenge ) + "\t" + state.session_id + "\t" + guest.connection + "\t" + local.id();
}

bool answer_challenge( const std::string &message )
{
    const auto f = fields( message );
    if( f.size() != 4 || f[0] != challenge || !fp3d_identity::valid_uuid( f[1] ) ||
        !fp3d_identity::valid_uuid( f[2] ) || f[3].size() != 128 || !host.player.empty() ) {
        return false;
    }
    state.session_id = f[1];
    host.connection = f[2];
    host.player = f[3];
    const std::string reply = std::string( hello ) + "\t" + host.nonce + "\t" + local.id() + "\t" + host.name;
    const auto proof = local.sign( message + "\n" + reply );
    if( proof.empty() ) {
        return false;
    }
    host.out = reply + "\t" + proof + "\n";
    return true;
}

std::string conflict_frame( const peer &client )
{
    return "CDDA-IN-USE-3\t" + state.session_id + "\t" + client.connection;
}

bool authenticate( peer &guest, const std::string &message )
{
    const auto f = fields( message );
    if( f.size() != 5 || f[0] != hello || !fp3d_identity::valid_uuid( f[1] ) ||
        f[2].size() != 128 || f[3].empty() || normalize_name( f[3] ) != f[3] ) {
        return false;
    }
    const auto transcript = challenge_for( guest ) + "\n" + message.substr( 0, message.rfind( '\t' ) );
    if( !fp3d_identity::verify( f[2], transcript, f[4] ) ) {
        return false;
    }
    guest.nonce = f[1];
    if( f[2] == local.id() || std::any_of( guests.begin(), guests.end(), [&]( const peer &p ) {
        return p.player == f[2];
    } ) ) {
        // Only a verified owner gets a reason. Never add the duplicate to the roster.
        const auto body = conflict_frame( guest );
        const auto proof = local.sign( guest.nonce + "\n" + body );
        if( !proof.empty() ) {
            guest.out += body + "\t" + proof + "\n";
            guest.rejecting = true;
        }
        return false;
    }
    guest.player = f[2];
    guest.name = f[3];
    return true;
}

void announce()
{
    state.members.resize( 1 );
    for( const auto &guest : guests ) {
        if( !guest.name.empty() ) {
            state.members.push_back( { guest.name, false, false, "lan:" + guest.player, guest.connection } );
        }
    }
    std::string roster = "\t" + state.save_label;
    for( const auto &member : state.members ) {
        roster += "\t" + member.player_id + "\t" + member.connection_id + "\t" + member.name;
    }
    for( auto &guest : guests ) {
        if( guest.name.empty() ) {
            continue;
        }
        const auto body = std::string( room_frame ) + "\t" + state.session_id + "\t" +
                          std::to_string( ++guest.sequence ) + roster;
        const auto proof = local.sign( guest.nonce + "\n" + body );
        const auto frame = body + "\t" + proof + "\n";
        if( !proof.empty() && guest.out.size() + frame.size() <= limit ) {
            guest.out += frame;
        } else {
            close_peer( guest );
        }
    }
}

std::string kick_frame( const peer &client )
{
    return "CDDA-KICK-3\t" + state.session_id + "\t" + client.connection;
}

std::string closing_frame( const peer &client )
{
    return "CDDA-CLOSE-3\t" + state.session_id + "\t" + std::to_string( client.sequence + 1 );
}

bool signed_notice( const std::string &message, const std::string &body )
{
    return message.size() == body.size() + 129 && message.compare( 0, body.size(), body ) == 0 &&
           message[body.size()] == '\t' && fp3d_identity::verify( host.player, host.nonce + "\n" + body,
                   message.substr( body.size() + 1 ) );
}

bool read_room( const std::string &message )
{
    const auto f = fields( message );
    if( f.size() < 11 || f.size() > 5 + 3 * fp3d_net::max_members ||
        ( f.size() - 5 ) % 3 != 0 || f[0] != room_frame ||
        f[1] != state.session_id || f[2] != std::to_string( host.sequence + 1 ) ||
        f[3] != safe_field( f[3] ) || f[4] != "lan:" + host.player ||
        !fp3d_identity::verify( host.player, host.nonce + "\n" + message.substr( 0, message.rfind( '\t' ) ),
                                f.back() ) ) {
        return false;
    }
    std::vector<member> members;
    bool found = false;
    for( size_t i = 4; i + 2 < f.size() - 1; i += 3 ) {
        const bool self = f[i] == "lan:" + local.id();
        if( f[i].size() != 132 || f[i].compare( 0, 4, "lan:" ) != 0 ||
            !fp3d_identity::valid_uuid( f[i + 1] ) || f[i + 2].empty() ||
            normalize_name( f[i + 2] ) != f[i + 2] || ( self && ( found || i == 4 ||
                    f[i + 1] != host.connection || f[i + 2] != host.name ) ) ) {
            return false;
        }
        members.push_back( { f[i + 2], i == 4, self, f[i], f[i + 1] } );
        found |= self;
    }
    if( !found ) {
        return false;
    }
    ++host.sequence;
    state.members = std::move( members );
    state.save_label = f[3];
    state.pending = false;
    state.error = issue::none;
    state.status = connection::connected;
    state.code = requested;
    return true;
}
// Authenticated capability probe and per-direction sequence space. The connection
// UUID is only a lookup key. The signature also binds the room, nonce and direction.
constexpr size_t prefix = 3 + 36 + 8 + 8 + 8 + 2 + 1;
constexpr size_t proof_bytes = 64;
static_assert( prefix + proof_bytes + fp3d_net::fast_limit <= fp3d_net::datagram_limit );

void append_number( std::string &out, std::uint64_t n, int count = 8 )
{
    for( int i = 0; i < count; ++i, n >>= 8 ) {
        out.push_back( static_cast<char>( n & 255 ) );
    }
}

std::uint64_t read_number( std::string_view in, size_t at, int count = 8 )
{
    std::uint64_t v = 0;
    for( int i = 0; i < count; ++i ) {
        v |= std::uint64_t( static_cast<unsigned char>( in[at + i] ) ) << ( i * 8 );
    }
    return v;
}

bool transmit( peer &p, fast_kind type, std::uint64_t tick, const std::string &data )
{
    auto &f = *p.fast;
    if( realtime_fd == INVALID_SOCKET || !f.target.sin_port || !f.target.sin_addr.s_addr ||
        data.size() > fp3d_net::fast_limit || p.connection.size() != 36 ) {
        return false;
    }
    const auto now = clock::now();
    std::string wire = "DU1" + p.connection;
    append_number( wire, f.sent + 1 );
    append_number( wire, tick );
    append_number( wire, f.received );
    append_number( wire, f.received ? std::min<std::int64_t>( 65535,
                   std::chrono::duration_cast<std::chrono::milliseconds>( now - f.arrival ).count() ) : 0, 2 );
    wire.push_back( static_cast<char>( type ) );
    wire += data;
    const auto signature = local.sign( transcript( p, wire, state.host ) );
    if( signature.size() != proof_bytes * 2 ) {
        return false;
    }
    for( size_t i = 0; i < signature.size(); i += 2 ) {
        unsigned byte = 0;
        std::from_chars( signature.data() + i, signature.data() + i + 2, byte, 16 );
        wire.push_back( static_cast<char>( byte ) );
    }
    if( sendto( realtime_fd, wire.data(), static_cast<int>( wire.size() ), 0,
                reinterpret_cast<const sockaddr *>( &f.target ), sizeof( f.target ) ) !=
        static_cast<int>( wire.size() ) ) {
        return false;
    }
    f.times[++f.sent % f.times.size()] = now;
    f.up += wire.size();
    f.frames += type == fast_kind::players;
    f.next = now + 220ms;
    return true;
}

void ingest( fast_link &f, std::string_view wire, const sockaddr_in &from, clock::time_point arrival )
{
    std::unique_lock<std::mutex> guard( f.lock );
    const auto seq = read_number( wire, 39 );
    const auto tick = read_number( wire, 47 );
    const auto echo = read_number( wire, 55 );
    const auto type = static_cast<fast_kind>( wire[prefix - 1] );
    const auto body = wire.substr( 0, wire.size() - proof_bytes );
    const auto data = body.substr( prefix );
    const bool delayed = seq <= f.received;
    if( !seq || ( delayed && ( f.received - seq >= f.history.size() ||
                               f.history.test( f.received - seq ) ) ) ||
        echo > f.sent || data.size() > fp3d_net::fast_limit ||
        ( type == fast_kind::pulse ? !data.empty() :
          data.empty() || ( f.hosting ? type != fast_kind::input :
                            type < fast_kind::players || type > fast_kind::vehicles ) ) ) {
        return;
    }
    // Only this reader advances the receive window. Let the game send
    // and drain the previous sample during the relatively costly verify.
    guard.unlock();
    constexpr char hex[] = "0123456789abcdef";
    std::string sig;
    sig.reserve( 128 );
    for( unsigned char b : wire.substr( body.size() ) ) {
        sig.push_back( hex[b >> 4] );
        sig.push_back( hex[b & 15] );
    }
    if( !fp3d_identity::verify( f.sender, f.incoming_prefix + std::string( body ), sig ) ) {
        return;
    }
    guard.lock();
    f.down += wire.size();
    if( delayed ) {
        // A verified late datagram fills a loss gap, but never moves the endpoint,
        // refreshes liveness, acknowledges input or reaches the simulation.
        f.history.set( f.received - seq );
        return;
    }
    const auto now = arrival;
    if( f.hosting ) {
        // Never redirect to an unsigned sender. Permit fresh signed NAT rebinding.
        if( f.target.sin_port != from.sin_port || f.target.sin_addr.s_addr != from.sin_addr.s_addr ) {
            f.confirmed = {};
            f.next = {};
            f.target = from;
        }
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
                                         static_cast<int>( read_number( wire, 63, 2 ) ) );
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
        f.input_arrival = arrival;
    }
    f.inbox.push_back( { type, tick, std::string( data ) } );
}

// One blocking socket wait per room, independent of rendering and map
// generation. Weak slots cannot deliver a late packet to a replacement peer.
class udp_reader
{
    public:
        ~udp_reader() {
            stop();
        }

        void stop() {
            stopping = true;
            if( worker.joinable() ) {
                worker.join();
            }
            slots = {};
        }

        void attach( size_t index, peer &p ) {
            auto &f = *p.fast;
            if( !f.connection.empty() ) {
                return;
            }
            f.hosting = state.host;
            f.connection = p.connection;
            f.sender = p.player;
            f.incoming_prefix = ( state.host ? "guest:" : "host:" ) + state.session_id +
                                p.connection + p.nonce;
            std::lock_guard<std::mutex> guard( registry );
            slots[index] = p.fast;
        }

        bool start() {
            if( worker.joinable() ) {
                return true;
            }
            stopping = false;
            try {
                worker = std::thread( &udp_reader::run, this, realtime_fd );
            } catch( const std::system_error & ) {
                return false;
            }
            return true;
        }

    private:
        std::array<std::weak_ptr<fast_link>, capacity> slots;
        std::mutex registry;
        std::atomic<bool> stopping{ false };
        std::thread worker;

        std::shared_ptr<fast_link> lookup( std::string_view key ) {
            std::lock_guard<std::mutex> guard( registry );
            for( const auto &slot : slots ) {
                if( auto link = slot.lock(); link && link->connection == key ) {
                    return link;
                }
            }
            return {};
        }

        void run( SOCKET fd ) {
            std::array<char, fp3d_net::datagram_limit + 1> bytes;
            while( !stopping ) {
                fd_set readable;
                FD_ZERO( &readable );
                FD_SET( fd, &readable );
                timeval timeout{ 0, 20000 };
                const int ready = select( 0, &readable, nullptr, nullptr, &timeout );
                if( ready == SOCKET_ERROR ) {
                    std::this_thread::sleep_for( 10ms );
                }
                if( ready <= 0 ) {
                    continue;
                }
                for( int i = 0; i < 32 && !stopping; ++i ) {
                    sockaddr_in from{};
                    int len = sizeof( from );
                    const int n = recvfrom( fd, bytes.data(), static_cast<int>( bytes.size() ), 0,
                                            reinterpret_cast<sockaddr *>( &from ), &len );
                    if( n < 0 ) {
                        break;
                    }
                    const auto arrival = clock::now();
                    if( static_cast<size_t>( n ) < prefix + proof_bytes || static_cast<size_t>( n ) >= bytes.size() ) {
                        continue;
                    }
                    const std::string_view packet( bytes.data(), n );
                    if( packet.substr( 0, 3 ) == "DU1" ) {
                        if( auto link = lookup( packet.substr( 3, 36 ) ) ) {
                            ingest( *link, packet, from, arrival );
                        }
                    }
                }
            }
        }
};

udp_reader reader;

void fast_tick()
{
    if( realtime_fd == INVALID_SOCKET ) {
        return;
    }
    if( udp_dns && udp_dns->done ) {
        std::lock_guard<std::mutex> guard( host.fast->lock );
        host.fast->target.sin_family = AF_INET;
        host.fast->target.sin_port = htons( options.port );
        host.fast->target.sin_addr = udp_dns->address;
        if( !host.fast->target.sin_addr.s_addr ) {
            unavailable = fallback::dns;
        }
        udp_dns.reset();
    }
    if( state.pending || state.code.empty() ) {
        return;
    }
    const auto start = clock::now();
    const auto service = [start]( peer &p, size_t index ) {
        if( p.name.empty() ) {
            return;
        }
        if( !reader.start() ) {
            unavailable = fallback::unavailable;
            close_socket( realtime_fd );
            return;
        }
        reader.attach( index, p );
        auto &f = *p.fast;
        std::lock_guard<std::mutex> guard( f.lock );
        if( !f.active() ) {
            f.inbox.clear();
        }
        if( start >= f.next && f.target.sin_port && f.target.sin_addr.s_addr ) {
            f.next = start + 220ms;
            transmit( p, fast_kind::pulse, 0, {} );
        }
    };
    if( state.host ) {
        for( size_t i = 0; i < guests.size() && realtime_fd != INVALID_SOCKET; ++i ) {
            service( guests[i], i );
        }
    } else {
        service( host, 0 );
    }
}

void drop( issue error )
{
    reset();
    state.error = error;
}
}
void configure( const udp_options &settings )
{
    if( state.code.empty() && !state.pending ) {
        options = settings;
    }
}

bool hybrid( const std::string &connection )
{
    const auto *p = find_peer( connection );
    if( !p ) {
        return false;
    }
    std::lock_guard<std::mutex> guard( p->fast->lock );
    return p->fast->active();
}

bool send_fast( const std::string &connection, fast_kind type, std::uint64_t tick, const std::string &data )
{
    auto *p = find_peer( connection );
    if( !p ) {
        return false;
    }
    std::lock_guard<std::mutex> guard( p->fast->lock );
    return p->fast->active() && !data.empty() &&
           ( state.host ? type >= fast_kind::players && type <= fast_kind::vehicles :
             type == fast_kind::input ) && transmit( *p, type, tick, data );
}

std::optional<fp3d_net::fast_message> receive_fast( const std::string &connection )
{
    auto *p = find_peer( connection );
    if( !p ) {
        return {};
    }
    // A higher UDP sequence must never overtake a queued reliable edge.
    if( state.host && p->channel.has_received() ) {
        return {};
    }
    auto &f = *p->fast;
    std::lock_guard<std::mutex> guard( f.lock );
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

bool send_message( const std::string &connection, fp3d_net::kind type, const std::string &data )
{
    peer *p = find_peer( connection );
    if( !p || !p->channel.enqueue( type, data ) ) {
        return false;
    }
    if( type == fp3d_net::kind::poses ) {
        std::lock_guard<std::mutex> guard( p->fast->lock );
        if( !p->fast->active() ) {
            ++p->fast->frames;
        }
    }
    return flush_control( *p );
}

bool update_ready( const std::string &key )
{
    const auto *p = find_peer( key );
    if( !p ) {
        return false;
    }
    if( p->channel.has_received() ) {
        return true;
    }
    auto &f = *p->fast;
    std::lock_guard<std::mutex> guard( f.lock );
    // A crowd can generate many actor batches per step. Only player corrections
    // warrant interrupting a frame wait. Leave all packets for service().
    return f.active() && std::any_of( f.inbox.begin(), f.inbox.end(), []( const auto &msg ) {
        return msg.type == fast_kind::players;
    } );
}

std::optional<fp3d_net::message> receive_message( const std::string &connection, bool command_only )
{
    peer *p = find_peer( connection );
    auto result = p ? p->channel.receive( command_only ) : std::nullopt;
    if( result && result->type == fp3d_net::kind::poses ) {
        std::lock_guard<std::mutex> guard( p->fast->lock );
        if( !p->fast->active() ) {
            ++p->fast->frames;
        }
    }
    return result;
}

fp3d_net::traffic traffic_stats( const std::string &connection )
{
    const auto *link = find_peer( connection );
    if( !link ) {
        return {};
    }
    auto data = link->channel.statistics();
    std::lock_guard<std::mutex> guard( link->fast->lock );
    const auto &f = *link->fast;
    data.hybrid = f.active();
    data.reason = data.hybrid ? fallback::none : unavailable != fallback::none ? unavailable :
                  ( f.sent < 6 && !state.host ) ? fallback::probing : fallback::timeout;
    data.udp_rtt = f.rtt;
    data.jitter = f.jitter;
    data.udp_bytes = f.up + f.down;
    data.wire_bytes = f.tcp_up + f.tcp_down + data.udp_bytes;
    data.up_bps = f.up_rate;
    data.down_bps = f.down_rate;
    const auto count = std::min<std::uint64_t>( f.received, f.history.size() );
    // Leave a short reorder grace window out of the loss estimate.
    constexpr size_t grace = 4;
    data.loss = count > grace ? 100. * ( count - grace - ( f.history >> grace ).count() ) /
                ( count - grace ) : 0;
    data.sync_hz = f.hz;
    data.tcp_pending = link->channel.queued_bytes() + link->out.size();
    data.tcp_retransmitted = link->retransmitted;
    data.tcp_timeouts = link->timeouts;
    return data;
}

int latency_ms( const std::string &connection )
{
    peer *p = find_peer( connection );
    if( !p ) {
        return -1;
    }
    std::lock_guard<std::mutex> guard( p->fast->lock );
    return p->fast->active() ? p->fast->rtt : p->channel.latency_ms();
}

const lobby_view &view() { return state; }
std::string addresses() { return local_addresses; }

std::vector<discovered_room> rooms()
{
    std::vector<discovered_room> result;
    result.reserve( seen.size() );
    for( const auto &entry : seen ) {
        result.push_back( entry.room );
    }
    return result;
}

void set_scanning( bool enabled )
{
    if( enabled && listener == INVALID_SOCKET && host.socket == INVALID_SOCKET ) {
        if( discovery_client == INVALID_SOCKET && initialize() ) {
            interfaces( default_port );
            discovery_client = udp_socket( 0, true );
            next_probe = {};
        }
    } else {
        close_socket( discovery_client );
        seen.clear();
    }
}

void refresh_scan()
{
    seen.clear();
    next_probe = {};
}

void set_identity_directory( const std::filesystem::path &directory )
{
    identity_directory = directory;
}

// A closesocket with unread input can reset the connection before the guest
// sees the final signed frame. Flush all peers together under one deadline.
static void drain_closed_room( std::array<peer, capacity> &closing )
{
    const auto deadline = clock::now() + 250ms;
    for( ;; ) {
        fd_set readable;
        fd_set writable;
        FD_ZERO( &readable );
        FD_ZERO( &writable );
        for( const auto &guest : closing ) {
            if( guest.socket != INVALID_SOCKET ) {
                FD_SET( guest.socket, &readable );
                if( !guest.out.empty() ) {
                    FD_SET( guest.socket, &writable );
                }
            }
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
                                   deadline - clock::now() ).count();
        if( !readable.fd_count || remaining <= 0 ) {
            break;
        }
        timeval timeout{ 0, static_cast<long>( remaining ) };
        if( select( 0, &readable, &writable, nullptr, &timeout ) <= 0 ) {
            break;
        }
        for( auto &guest : closing ) {
            const SOCKET fd = guest.socket;
            if( fd == INVALID_SOCKET ) {
                continue;
            }
            if( FD_ISSET( fd, &writable ) ) {
                const int n = send( fd, guest.out.data(), static_cast<int>( guest.out.size() ), 0 );
                if( n > 0 ) {
                    guest.out.erase( 0, n );
                    if( guest.out.empty() ) {
                        shutdown( fd, SD_SEND );
                    }
                } else if( n == 0 || !blocked() ) {
                    close_peer( guest );
                    continue;
                }
            }
            if( FD_ISSET( fd, &readable ) ) {
                char discard[limit];
                const int n = recv( fd, discard, sizeof( discard ), 0 );
                if( n == 0 || ( n == SOCKET_ERROR && !blocked() ) ) {
                    close_peer( guest );
                }
            }
        }
    }
    for( auto &guest : closing ) {
        close_peer( guest );
    }
    WSACleanup();
}

static void finish_room()
{
    for( auto &guest : guests ) {
        if( guest.socket == INVALID_SOCKET || guest.name.empty() ) {
            close_peer( guest );
            continue;
        }
        const auto body = closing_frame( guest );
        const auto proof = local.sign( guest.nonce + "\n" + body );
        if( proof.empty() ) {
            close_peer( guest );
            continue;
        }
        guest.out += body + "\t" + proof + "\n";
        // Try the final frame immediately even if no background slot is free.
        const int n = send( guest.socket, guest.out.data(), static_cast<int>( guest.out.size() ), 0 );
        if( n > 0 ) {
            guest.out.erase( 0, n );
            if( guest.out.empty() ) {
                shutdown( guest.socket, SD_SEND );
            }
        }
    }
    // One bounded drain can outlive the lobby. It owns its sockets and one
    // Winsock reference, and has no access to game state or live credentials.
    static std::future<void> drain;
    if( std::none_of( guests.begin(), guests.end(), []( const peer &p ) {
        return p.socket != INVALID_SOCKET;
    } ) || ( drain.valid() && drain.wait_for( 0ms ) != std::future_status::ready ) ) {
        return;
    }
    WSADATA wsa{};
    if( WSAStartup( MAKEWORD( 2, 2 ), &wsa ) != 0 ) {
        return;
    }
    auto closing = std::make_shared<std::array<peer, capacity>>();
    closing->swap( guests );
    try {
        drain = std::async( std::launch::async, [closing] {
            drain_closed_room( *closing );
        } );
    } catch( const std::system_error & ) {
        closing->swap( guests );
        WSACleanup();
    }
}

bool kick( const std::string &connection )
{
    peer *guest = state.host ? find_peer( connection ) : nullptr;
    if( !guest ) {
        return false;
    }
    const auto body = kick_frame( *guest );
    const auto proof = local.sign( guest->nonce + "\n" + body );
    if( proof.empty() ) {
        return false;
    }
    // Revoke access immediately. Finish any partially sent line before the
    // signed terminal notice so the client won't mistake this for a timeout.
    guest->out += body + "\t" + proof + "\n";
    guest->kicking = true;
    guest->name.clear();
    guest->player.clear();
    guest->deadline = clock::now() + 2s;
    announce();
    return true;
}

void reset()
{
    reader.stop();
    if( state.host ) {
        finish_room();
    }
    for( auto &guest : guests ) {
        close_peer( guest );
    }
    local.clear();
    close_peer( host );
    close_socket( listener );
    close_socket( realtime_fd );
    tcp_dns.reset();
    udp_dns.reset();
    unavailable = fallback::none;
    close_socket( discovery_server );
    set_scanning( false );
    if( online ) {
        WSACleanup();
        online = false;
    }
    state = {};
    state.status = connection::authenticated;
    joining = false;
    requested.clear();
    local_addresses.clear();
}

void create( const std::string &nickname, std::uint16_t port, bool advertise, bool loopback_only )
{
    reset();
    const auto name = normalize_name( nickname );
    state.session_id = fp3d_identity::uuid();
    const auto connection_id = fp3d_identity::uuid();
    if( name.empty() || !port || !initialize() || state.session_id.empty() ||
        connection_id.empty() || !local.open( identity_directory ) ) {
        drop( issue::service );
        return;
    }
    listener = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
    BOOL exclusive = TRUE;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons( port );
    if( loopback_only ) {
        address.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
    }
    if( listener == INVALID_SOCKET || !nonblocking( listener ) ||
        setsockopt( listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                    reinterpret_cast<const char *>( &exclusive ), sizeof( exclusive ) ) != 0 ||
        bind( listener, reinterpret_cast<const sockaddr *>( &address ), sizeof( address ) ) != 0 ||
        listen( listener, static_cast<int>( capacity ) ) != 0 ) {
        drop( issue::service );
        return;
    }
    local_addresses = interfaces( port );
    if( options.enabled && options.port && options.port != discovery_port ) {
        realtime_fd = udp_socket( options.port, false );
    }
    if( realtime_fd == INVALID_SOCKET ) {
        unavailable = options.enabled ? fallback::unavailable : fallback::disabled;
    }
    if( advertise ) {
        discovery_server = udp_socket( discovery_port, false );
        next_reply = {};
    }
    state.status = connection::connected;
    state.host = true;
    state.code = std::to_string( port );
    state.members = { { name, true, true, "lan:" + local.id(), connection_id } };
}

void join( const std::string &address, const std::string &nickname )
{
    reset();
    const auto ep = parse_server( address, default_port );
    const auto name = normalize_name( nickname );
    if( !ep || name.empty() || !initialize() ) {
        drop( issue::not_found );
        return;
    }
    host.nonce = fp3d_identity::uuid();
    if( host.nonce.empty() || !local.open( identity_directory ) ) {
        drop( issue::service );
        return;
    }
    host.name = name;
    host.deadline = clock::now() + 8s;
    requested = ep->ip + ":" + std::to_string( ep->port );
    state.pending = true;
    pending_port = ep->port;
    tcp_dns = resolve( ep->ip );
    const auto udp = parse_server( options.address.empty() ? ep->ip : options.address, options.port );
    if( options.enabled && udp ) {
        realtime_fd = udp_socket( 0, false );
        udp_dns = udp->ip == ep->ip ? tcp_dns : resolve( udp->ip );
    }
    if( realtime_fd == INVALID_SOCKET ) {
        unavailable = options.enabled ? fallback::unavailable : fallback::disabled;
    }
}

static void connect_resolved()
{
    const auto address = tcp_dns->address;
    tcp_dns.reset();
    if( !address.s_addr ) {
        drop( issue::not_found );
        return;
    }
    host.socket = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons( pending_port );
    sa.sin_addr = address;
    if( host.socket == INVALID_SOCKET || !realtime_socket( host.socket ) ) {
        drop( issue::service );
        return;
    }
    const int started = connect( host.socket, reinterpret_cast<const sockaddr *>( &sa ), sizeof( sa ) );
    if( started != 0 && !blocked() ) {
        drop( issue::not_found );
        return;
    }
    joining = started != 0;
}

void choose_save( const std::string &label )
{
    if( state.host ) {
        state.save_label = safe_field( label );
        announce();
    }
}

void tick()
{
    discovery_tick();
    if( tcp_dns ) {
        if( clock::now() >= host.deadline ) {
            drop( issue::room_timeout );
            return;
        }
        if( !tcp_dns->done ) {
            return;
        }
        connect_resolved();
    }
    fast_tick();
    if( listener != INVALID_SOCKET ) {
        for( size_t i = 0; i <= capacity; ++i ) {
            SOCKET fd = accept( listener, nullptr, nullptr );
            if( fd == INVALID_SOCKET ) {
                break;
            }
            bool placed = false;
            for( auto &guest : guests ) {
                if( guest.socket == INVALID_SOCKET && realtime_socket( fd ) ) {
                    guest.connection = fp3d_identity::uuid();
                    if( guest.connection.empty() ) {
                        break;
                    }
                    guest.out = challenge_for( guest ) + "\n";
                    guest.channel = {};
                    guest.socket = fd;
                    guest.deadline = clock::now() + 8s;
                    placed = true;
                    break;
                }
            }
            if( !placed ) {
                close_socket( fd );
            }
        }
        bool changed = false;
        for( auto &guest : guests ) {
            if( guest.socket == INVALID_SOCKET ) {
                continue;
            }
            if( guest.kicking ) {
                // Drain incoming bytes without dispatching commands while the
                // final notice is in flight. The guest closes after receipt.
                guest.in.clear();
                if( clock::now() >= guest.deadline || !exchange( guest ) ) {
                    close_peer( guest );
                }
                continue;
            }
            if( ( !guest.name.empty() && !send_fragments( guest ) ) ||
                !exchange( guest ) || ( guest.name.empty() && clock::now() > guest.deadline ) ) {
                changed |= !guest.name.empty();
                close_peer( guest );
                continue;
            }
            std::string message;
            if( guest.rejecting ) {
                if( guest.out.empty() ) {
                    shutdown( guest.socket, SD_SEND );
                    close_peer( guest );
                }
                continue;
            }
            if( guest.name.empty() && line( guest, message ) ) {
                if( authenticate( guest, message ) ) {
                    changed = true;
                } else if( !guest.rejecting ) {
                    close_peer( guest );
                }
            }
            while( !guest.name.empty() && line( guest, message ) ) {
                if( !read_fragment( guest, message ) ) {
                    changed = true;
                    close_peer( guest );
                    break;
                }
            }
            if( guest.socket != INVALID_SOCKET && !guest.name.empty() && !flush_control( guest ) ) {
                changed = true;
                close_peer( guest );
            }
        }
        if( changed ) {
            announce();
        }
    } else if( host.socket != INVALID_SOCKET ) {
        if( state.pending && clock::now() >= host.deadline ) {
            drop( issue::room_timeout );
            return;
        }
        if( joining ) {
            fd_set ready, failed;
            FD_ZERO( &ready );
            FD_ZERO( &failed );
            FD_SET( host.socket, &ready );
            FD_SET( host.socket, &failed );
            timeval no_wait{};
            if( select( 0, nullptr, &ready, &failed, &no_wait ) == SOCKET_ERROR ||
                FD_ISSET( host.socket, &failed ) ) {
                drop( issue::not_found );
                return;
            }
            if( !FD_ISSET( host.socket, &ready ) ) {
                return;
            }
            joining = false;
        }
        if( ( !state.pending && !send_fragments( host ) ) || !exchange( host ) ) {
            // A relay can send FIN while the room is still open. Only the
            // signed close notice below should stop an admitted guest from rejoining.
            drop( state.pending ? issue::not_found : issue::room_timeout );
            return;
        }
        std::string msg;
        while( line( host, msg ) ) {
            if( state.pending && !host.player.empty() &&
                signed_notice( msg, conflict_frame( host ) ) ) {
                drop( issue::identity_in_use );
                return;
            }
            if( !state.pending && msg.compare( 0, 12, "CDDA-KICK-3\t" ) == 0 &&
                signed_notice( msg, kick_frame( host ) ) ) {
                drop( issue::kicked );
                return;
            }
            if( !state.pending && msg.compare( 0, 13, "CDDA-CLOSE-3\t" ) == 0 &&
                signed_notice( msg, closing_frame( host ) ) ) {
                drop( issue::closed );
                return;
            }
            const bool accepted = host.player.empty() ? answer_challenge( msg ) :
                                  !state.pending && msg.compare( 0, 3, "G4:" ) == 0 ?
                                  read_fragment( host, msg ) : read_room( msg );
            if( !accepted ) {
                drop( issue::service );
                return;
            }
        }
        if( !state.pending && !flush_control( host ) ) {
            drop( issue::room_timeout );
        }
    }
}
#else
const lobby_view &view()
{
    static const lobby_view unavailable{ connection::unavailable, issue::setup, false, false, {}, {}, {} };
    return unavailable;
}
std::string addresses() { return {}; }
void configure( const udp_options & ) {}
bool hybrid( const std::string & ) { return false; }
bool send_fast( const std::string &, fp3d_net::fast_kind, std::uint64_t, const std::string & ) { return false; }
std::optional<fp3d_net::fast_message> receive_fast( const std::string & ) { return {}; }
void set_identity_directory( const std::filesystem::path & ) {}
bool kick( const std::string & ) { return false; }
void reset() {}
bool send_message( const std::string &, fp3d_net::kind, const std::string & ) { return false; }
bool update_ready( const std::string & ) { return false; }
std::optional<fp3d_net::message> receive_message( const std::string &, bool ) { return std::nullopt; }
int latency_ms( const std::string & ) { return -1; }
fp3d_net::traffic traffic_stats( const std::string & ) { return {}; }
void tick() {}
std::vector<discovered_room> rooms() { return {}; }
void set_scanning( bool ) {}
void refresh_scan() {}
void create( const std::string &, std::uint16_t, bool, bool ) {}
void join( const std::string &, const std::string & ) {}
void choose_save( const std::string & ) {}
#endif
}
