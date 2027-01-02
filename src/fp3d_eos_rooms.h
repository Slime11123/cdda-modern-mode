#pragma once

#include <algorithm>
#include <chrono>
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
    using clock = std::chrono::steady_clock;
    clock::time_point manual_after{};

    int refresh_seconds( clock::time_point now = clock::now() ) const {
        return now >= manual_after ? 0 :
               static_cast<int>( std::chrono::ceil<std::chrono::seconds>( manual_after - now ).count() );
    }

    bool request_refresh( clock::time_point now ) {
        if( busy || now < manual_after ) {
            return false;
        }
        manual_after = now + std::chrono::seconds( 3 );
        return true;
    }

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
