#include "fp3d_respawn_picker.h"

#include <algorithm>
#include <string_view>

#include "cata_imgui.h"
#include "fp3d_modern_ui.h"
#include "fp3d_quick_menu.h"
#include "fp3d_ui_language.h"
#include "imgui/imgui.h"

namespace fp3d_multiplayer
{
static bool return_pending = false;

void queue_lobby_return()
{
    return_pending = true;
}

bool take_lobby_return()
{
    return std::exchange( return_pending, false );
}

std::optional<respawn_choice> respawn_picker::poll( const respawn_targets &players,
        bool failed, respawn_role role, bool fallback_start )
{
    using fp3d_ui::text;
    const bool solo = role == respawn_role::solo;
    const auto *hint = text( "Find a safe spot within three tiles of this player.",
                             "在该玩家周围三格内寻找安全位置。" );
    const auto *near_hint = players.empty() ?
                            text( "No living players online.", "当前没有在线的存活玩家。" ) : hint;
    if( displayed != players || unavailable != failed ) {
        // A teammate may respawn between drawing the menu and consuming its
        // choice. Only the player submenu binds rows to the old roster.
        if( nearby || unavailable != failed ) {
            panel.reset();
        } else if( panel && displayed.empty() != players.empty() ) {
            fp3d_quick_menu::set_dropdown_available( *panel, "MP_NEARBY", !players.empty(), near_hint );
        }
        displayed = players;
        unavailable = failed;
    }
    if( panel ) {
        const auto choice = fp3d_quick_menu::take_dropdown_choice( *panel );
        if( !choice && panel->get_is_open() ) {
            return std::nullopt;
        }
        panel.reset();
        const std::string_view cmd = choice && choice->command ? choice->command : "";
        nearby = cmd == "MP_NEARBY" && !displayed.empty();
        if( cmd == "MP_LEAVE" ) {
            return respawn_choice{ true, 0 };
        }
        if( solo && cmd == "SOLO_CREATE" ) {
            return respawn_choice{ true, 0, true };
        }
        if( cmd == "MP_RESPAWN" ) {
            return respawn_choice{ false, choice->switch_target };
        }
    }

    std::vector<fp3d_quick_menu::entry> rows;
    rows.push_back( { failed ? text( "No safe spot. Choose again.", "无安全位置，请重新选择" ) :
                      text( "You have died", "你已死亡" ),
                      text( "Your character and world will be kept.", "角色和世界将保留。" ),
                      ACTION_NULL, nullptr, false } );
    if( solo ) {
        rows.push_back( { text( "Respawn", "复活" ),
                          fallback_start ? text( "Return near the position where you entered this session.",
                                                 "旧存档未记录出生点，返回本次进入世界时的位置附近。" ) :
                          text( "Return to this character’s first spawn.", "返回这个角色首次进入存档时的出生位置。" ),
                          ACTION_NULL, "MP_RESPAWN" } );
        rows.push_back( { text( "New character", "新建角色" ),
                          text( "Create a separate save in this world. You can still load and revive this character.",
                                "在同一世界另建存档，原角色仍可读档复活。" ),
                          ACTION_NULL, "SOLO_CREATE" } );
        rows.push_back( { text( "Save and return to main menu", "保存并返回主菜单" ),
                          text( "Choose again when you load this character.", "下次载入该角色时可继续选择复活。" ),
                          ACTION_NULL, "MP_LEAVE" } );
    } else if( nearby ) {
        for( const auto &[id, name] : displayed ) {
            rows.push_back( { name.c_str(), hint, ACTION_NULL, "MP_RESPAWN", true, true, id } );
        }
        rows.push_back( { text( "Back", "返回" ), text( "Other respawn options", "其他重生选项" ),
                          ACTION_NULL, "MP_BACK" } );
    } else {
        rows.push_back( { fallback_start ? text( "Respawn at room start", "在开房位置重生" ) :
                          text( "Respawn at world spawn", "在世界出生点重生" ),
                          fallback_start ? text( "No saved spawn point. Return to where the host opened this room.",
                                             "未记录出生点，返回房主开启本次房间时的位置。" ) :
                          text( "Use the host's world spawn, or your original spawn if unset.",
                                "在房主设置的世界重生点附近重生，未设置时沿用角色出生点。" ),
                          ACTION_NULL, "MP_RESPAWN" } );
        rows.push_back( { text( "Respawn near a player", "在其他玩家附近重生" ),
                          near_hint, ACTION_NULL, "MP_NEARBY", !displayed.empty() } );
        rows.push_back( { text( "Return to lobby", "返回多人大厅" ),
                          role == respawn_role::host ? text( "Save and close the room for everyone.", "保存并关闭房间，所有玩家将断开连接。" ) :
                          text( "Stay here next time you join.", "下次进入房间时继续选择重生位置。" ),
                          ACTION_NULL, "MP_LEAVE" } );
    }
    const int scale = fp3d_modern_ui::scale_percent();
    const auto size = ImGui::GetIO().DisplaySize;
    const point anchor( static_cast<int>( size.x / 2 ) - 130 * scale / 100,
                        static_cast<int>( size.y / 2 ) - ( 48 + 16 * static_cast<int>( rows.size() ) ) * scale / 100 );
    // A previous life may have ended with the pointer held. As for the tile
    // dropdown, start a new menu with no inherited press, keeping the cursor.
    auto &io = ImGui::GetIO();
    const ImVec2 cursor = io.MousePos;
    io.ClearInputMouse();
    io.AddMousePosEvent( cursor.x, cursor.y );
    panel = fp3d_quick_menu::create_dropdown( rows, anchor, scale );
    return std::nullopt;
}
}
