#pragma once

#include "fp3d_eos_directory.h"
#include "fp3d_eos_lobby.h"
#include "fp3d_ui_language.h"

namespace fp3d_eos
{
// Local presentation only. Guests never inherit the host's panel preference.
inline bool browsing_rooms = false;
inline bool show_during_play = true;

inline const char *directory_message()
{
    if( view().status == connection::unavailable ) {
        return fp3d_ui::text( "EOS offline", "EOS 暂时离线" );
    }
    if( directory().retrying ) {
        return fp3d_ui::text( "Reconnecting…", "正在重连大厅…" );
    }
    return fp3d_ui::text( "Joining lobby…", "正在进入大厅…" );
}

inline const char *activity_text( activity mode )
{
    switch( mode ) {
        case activity::solo:
            return fp3d_ui::text( "Single-player", "单人游戏中" );
        case activity::multiplayer:
            return fp3d_ui::text( "Multiplayer", "多人游戏中" );
        case activity::online:
            return fp3d_ui::text( "Online", "在线" );
    }
    return "";
}
}
