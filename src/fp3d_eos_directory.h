#pragma once

#include <optional>
#include <string>
#include <vector>

namespace fp3d_eos
{
// The public directory is unrelated to room membership and game transport.
enum class activity { online, solo, multiplayer, syncing };
struct player_status {
    std::string name;
    activity playing = activity::online;
    bool self = false;
};
struct directory_view {
    std::vector<player_status> players;
    bool retrying = false;
};

std::string encode_status( const std::string &name, activity playing );
std::optional<player_status> decode_status( const std::string &value, bool self );
const directory_view &directory();
void open_directory( const std::string &saved_name );
bool directory_requested();
void set_directory_name( const std::string &name );
void set_activity( activity playing );
void close_directory();
}
