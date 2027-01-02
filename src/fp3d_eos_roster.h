#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fp3d_eos_directory.h"

namespace fp3d_eos::directory_pages
{
inline constexpr char bucket[] = "cdda-modern-directory-v1";
inline constexpr char prefix[] = "cddamodernstatusv1p";
inline constexpr size_t per_chunk = 8;
inline constexpr size_t page_size = 64;
using snapshot = std::array<std::string, page_size / per_chunk>;

inline bool valid_page( std::string_view id )
{
    constexpr size_t n = sizeof( prefix ) - 1;
    return id.size() > n && id.size() <= n + 10 && id.substr( 0, n ) == prefix &&
           id[n] != '0' && id.find_first_not_of( "0123456789", n ) == std::string_view::npos;
}

inline std::string key( size_t i )
{
    return "cdda_roster_v1_" + std::to_string( i );
}

// A lobby search cannot read member attributes. The current owner publishes
// a display-only snapshot of this page. Eight 98-byte statuses plus separators
// fit in one EOS string. Overwrite unused chunks too when people leave.
inline snapshot pack( const std::vector<player_status> &local, const std::string &self )
{
    snapshot chunks;
    chunks.fill( "1" );
    size_t n = 0;
    const auto append = [&]( const std::string &value ) {
        if( !value.empty() && n < page_size ) {
            chunks[n++ / per_chunk] += "\n" + value;
        }
    };
    append( self );
    for( const auto &player : local ) {
        if( !player.self ) {
            append( encode_status( player.name, player.playing ) );
        }
    }
    return chunks;
}

inline std::vector<player_status> unpack( const snapshot &chunks, unsigned members )
{
    std::vector<player_status> players;
    for( const auto &chunk : chunks ) {
        if( chunk.empty() || chunk.front() != '1' || chunk.size() > 1 + per_chunk * 99 ) {
            return {};
        }
        size_t part = 0;
        for( size_t pos = 1; pos < chunk.size(); ) {
            if( chunk[pos] != '\n' || ++part > per_chunk || players.size() >= members ) {
                return {};
            }
            const auto end = chunk.find( '\n', pos + 1 );
            auto player = decode_status( chunk.substr( pos + 1, end - pos - 1 ), false );
            if( !player ) {
                return {};
            }
            players.push_back( std::move( *player ) );
            pos = end;
        }
    }
    return players;
}

struct cache {
    using clock = std::chrono::steady_clock;
    using pages = std::map<std::string, std::vector<player_status>>;
    std::vector<player_status> local;
    pages remote;
    clock::time_point expires{};

    void replace( pages found, clock::time_point now ) {
        remote = std::move( found );
        expires = now + std::chrono::seconds( 30 );
    }

    void update_local( directory_view &out, const std::string &home,
                       std::vector<player_status> players, clock::time_point now ) {
        // A single busy page can generate many member notifications between
        // searches. Avoid sorting the global roster on unchanged local reads.
        const auto same = []( const player_status &a, const player_status &b ) {
            return a.self == b.self && a.playing == b.playing && a.name == b.name;
        };
        if( !out.players.empty() && ( remote.empty() || now < expires ) &&
            std::equal( local.begin(), local.end(), players.begin(), players.end(), same ) ) {
            return;
        }
        local = std::move( players );
        merge( out, home, now );
    }

    void merge( directory_view &out, const std::string &home, clock::time_point now ) {
        if( now >= expires ) {
            remote.clear();
        }
        // Each page appears once. Names are not identities and may be shared.
        out.players = local;
        for( const auto &[id, players] : remote ) {
            if( id != home ) {
                out.players.insert( out.players.end(), players.begin(), players.end() );
            }
        }
        std::stable_sort( out.players.begin(), out.players.end(), []( const auto &a, const auto &b ) {
            return a.self != b.self ? a.self : a.name < b.name;
        } );
    }
};
} // namespace fp3d_eos::directory_pages
