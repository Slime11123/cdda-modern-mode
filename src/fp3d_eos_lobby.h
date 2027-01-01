#pragma once
#include <string>
#include "fp3d_net_channel.h"
#include "fp3d_fast.h"
#include <vector>

namespace fp3d_eos
{
enum class connection { unavailable, connecting, authenticated, connected };
enum class issue { none, setup, service, room_timeout, not_found, full, closed, identity_in_use, kicked };
struct member {
    std::string name;
    bool host = false;
    bool self = false;
    std::string player_id = {};
    std::string connection_id = {};
};
struct lobby_view {
    connection status = connection::unavailable;
    issue error = issue::none;
    bool pending = false;
    bool host = false;
    std::string code;
    std::string save_label;
    std::vector<member> members;
    std::string session_id = {};
};

const lobby_view &view();
bool send_message( const std::string &key, fp3d_net::kind type, const std::string &data );
bool hybrid( const std::string &key );
bool send_fast( const std::string &key, fp3d_net::fast_kind type, std::uint64_t tick,
                const std::string &data );
std::optional<fp3d_net::fast_message> receive_fast( const std::string &key );
bool update_ready( const std::string &key );
std::optional<fp3d_net::message> receive_message( const std::string &key, bool command_only = false );
int latency_ms( const std::string &key );
fp3d_net::traffic traffic_stats( const std::string &key );
bool transport_open( const std::string &key );
std::string normalize_name( const std::string &name );
std::string normalize_code( const std::string &code );
void start();
void tick();
void stop();
void create( const std::string &name );
void join( const std::string &code, const std::string &name );
void choose_save( const std::string &display_label );
bool kick( const std::string &connection );
void leave();
}
