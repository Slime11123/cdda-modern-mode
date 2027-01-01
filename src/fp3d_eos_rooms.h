#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "fp3d_eos_lobby.h"

namespace fp3d_eos
{
struct room_entry {
    std::string code;
    std::string title;
    unsigned players = 0;
    unsigned capacity = 0;
    bool locked = false;

    bool full() const {
        return capacity == 0 || players >= capacity;
    }
};

struct room_browser {
    std::vector<room_entry> rooms;
    bool busy = false;
    bool failed = false;
    bool scanned = false;

    const room_entry *find( const std::string &code ) const {
        for( const auto &room : rooms ) {
            if( room.code == code ) {
                return &room;
            }
        }
        return nullptr;
    }
};

inline std::string default_title( const std::string &nickname )
{
    return normalize_name( nickname ) + "的游戏房间";
}

inline bool valid_password( const std::string &value )
{
    return !normalize_name( value ).empty() && value.size() <= 96;
}

enum class access_error { none, password_required, denied, timed_out, invalid_settings };
const room_browser &browse_rooms( bool refresh = false );
const std::string &room_title();
bool room_locked();
bool checking_password();
access_error room_error();
void host_room( const std::string &nickname, const std::string &title, bool locked,
                const std::string &password );
void enter_room( const std::string &code, const std::string &nickname, const std::string &password );
void forget_password();
}

namespace fp3d_multiplayer
{
// Keep the same save-preview lifecycle as IP and LAN, including retries.
void host_eos( const std::string &nickname, const std::string &title, bool locked,
               const std::string &password );
void enter_eos( const std::string &code, const std::string &nickname, const std::string &password );
}
