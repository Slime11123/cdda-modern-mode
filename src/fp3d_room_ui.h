#pragma once

#include "fp3d_multiplayer.h"
#include "fp3d_ui_language.h"
#include "imgui/imgui.h"
#include "input.h"

namespace fp3d_multiplayer
{
inline bool lobby_back_requested( const std::string &action, const input_event &event )
{
    if( action != "QUIT" ) {
        return false;
    }
    if( event.type != input_event_t::keyboard_char && event.type != input_event_t::keyboard_code ) {
        return true;
    }
    // QUIT also binds printable characters. WantTextInput lags focus by one frame.
    return event.get_first_input() == KEY_ESCAPE ||
           ( !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() );
}

inline void draw_room_code( method transport, const lobby_view &room )
{
    if( transport != method::eos || room.code.empty() ) {
        return;
    }
    const char *label = fp3d_ui::text( "Room code: ", "房间代码：" );
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::TextUnformatted( label );
    // On narrow player lists, wrap the entire code to the next line.
    if( ImGui::CalcTextSize( label ).x + ImGui::CalcTextSize( room.code.c_str() ).x <= width ) {
        ImGui::SameLine( 0.f, 0.f );
    }
    ImGui::TextUnformatted( room.code.c_str() );
}
} // namespace fp3d_multiplayer
