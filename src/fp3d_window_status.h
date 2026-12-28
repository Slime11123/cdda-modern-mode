#pragma once

#include <string>

#include "fp3d_ui_language.h"
#if defined(_WIN32)
#include "fp3d_multiplayer.h"
#include "fp3d_net_channel.h"
#endif

namespace fp3d_ui
{
// The guest world is presented from the lobby, outside the local game loop.
inline void append_play_status( std::string &title, bool in_world, bool peer_session )
{
#if defined(_WIN32)
    if( peer_session || fp3d_multiplayer::session_phase() == fp3d_multiplayer::phase::hosting ) {
        const auto count = fp3d_multiplayer::view().members.size();
        if( count != 0 ) {
            title += text( " | Multiplayer ", " | 正在多人游戏中 " );
            title += std::to_string( count );
            title += '/';
            title += std::to_string( fp3d_net::max_members );
        }
        return;
    }
#else
    ( void )peer_session;
#endif
    if( in_world ) {
        title += text( " | Single player", " | 单人游戏中" );
    }
}
} // namespace fp3d_ui
