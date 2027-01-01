#pragma once
#include "fp3d_lan_lobby.h"

namespace fp3d_multiplayer
{
using fp3d_eos::connection;
using fp3d_eos::issue;
using fp3d_eos::lobby_view;
using fp3d_eos::normalize_code;
using fp3d_eos::normalize_name;
bool has_saved_name( const std::string &saved, const std::string &draft );
enum class method { eos, lan, ip };
method selected_method();
bool is_direct();
void select_method( method value );
const lobby_view &eos_view();
const lobby_view &view();
bool send_message( const std::string &key, fp3d_net::kind type, const std::string &data );
std::optional<fp3d_net::message> receive_message( const std::string &key, bool command_only = false );
int latency_ms( const std::string &key );
fp3d_net::traffic traffic_stats( const std::string &key );
bool hybrid( const std::string &key );
bool send_fast( const std::string &key, fp3d_net::fast_kind type, std::uint64_t tick,
                const std::string &data );
std::optional<fp3d_net::fast_message> receive_fast( const std::string &key );
bool kick( const std::string &key );
bool transport_open( const std::string &key );
void start();
void stop();
void tick();
bool guest_update_ready();
enum class phase { lobby, loading, hosting, creating_guest };
void guest_creation( bool active );
phase session_phase();
bool begin_loading( const std::filesystem::path &world );
const std::string &world_id();
const fp3d_eos::member &host_identity();
void finish_loading( bool success );
void create( const std::string &name, std::uint16_t port );
void join( const std::string &code, const std::string &name );
void choose_save( const std::string &label, std::string preview = {} );
void leave();
}
