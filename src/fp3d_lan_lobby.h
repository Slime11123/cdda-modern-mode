#pragma once
#include "fp3d_eos_lobby.h"
#include "fp3d_net_channel.h"
#include "fp3d_fast.h"
#include <cstdint>
#include <filesystem>
#include <optional>

namespace fp3d_lan
{
constexpr std::uint16_t default_port = 27580;
struct endpoint {
    std::string ip;
    std::uint16_t port;
};
std::optional<endpoint> parse_endpoint( const std::string &address );
struct udp_options {
    bool enabled = true;
    std::uint16_t port = default_port;
    std::string address;
};
void configure( const udp_options &settings );
std::optional<endpoint> parse_server( const std::string &address, int port );
bool hybrid( const std::string &connection );
bool send_fast( const std::string &connection, fp3d_net::fast_kind type, std::uint64_t tick,
                const std::string &data );
std::optional<fp3d_net::fast_message> receive_fast( const std::string &connection );
struct discovered_room {
    std::string address;
    std::string host;
};
const fp3d_eos::lobby_view &view();
std::string discovery_response( const fp3d_eos::lobby_view &lobby );
std::vector<discovered_room> rooms();
void set_scanning( bool enabled );
void refresh_scan();
void set_identity_directory( const std::filesystem::path &directory );
bool kick( const std::string &connection );
void reset();
void tick();
bool send_message( const std::string &connection, fp3d_net::kind type, const std::string &data );
bool update_ready( const std::string &key );
std::optional<fp3d_net::message> receive_message( const std::string &connection, bool command_only = false );
int latency_ms( const std::string &connection );
fp3d_net::traffic traffic_stats( const std::string &connection );
void create( const std::string &name, std::uint16_t port, bool advertise, bool loopback_only = false );
void join( const std::string &address, const std::string &name );
void choose_save( const std::string &label );
std::string addresses();
}
