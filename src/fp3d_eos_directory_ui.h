#pragma once

#include "fp3d_eos_directory.h"
#include "fp3d_eos_lobby.h"
#include "fp3d_ui_language.h"

namespace fp3d_eos
{
// The title owns the public panel across all its child dialogs. A guest's
// gameplay loop also lives inside the title, even when displaying a modal.
class directory_panel_scope
{
    public:
        explicit directory_panel_scope( bool show ) : previous( visible ) {
            visible = show;
        }
        ~directory_panel_scope() {
            visible = previous;
        }
        directory_panel_scope( const directory_panel_scope & ) = delete;
        directory_panel_scope &operator=( const directory_panel_scope & ) = delete;

        void set_guest_admitted( bool admitted ) {
            visible = !admitted;
        }
        static bool active() {
            return visible && directory_requested();
        }

    private:
        inline static bool visible = false;
        bool previous;
};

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
        case activity::syncing:
            return fp3d_ui::text( "Syncing…", "待同步" );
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
