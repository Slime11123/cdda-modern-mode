#include "main_menu.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <initializer_list>
#include <istream>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <thread>
#include <utility>

#if defined(EMSCRIPTEN)
#include <emscripten.h>
#endif

#include "auto_pickup.h"
#include "avatar.h"
#include "cata_path.h"
#include "cata_scope_helpers.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "character_id.h"
#include "color.h"
#include "debug.h"
#include "enums.h"
#include "filesystem.h"
#include "fp3d_ui_language.h"
#include "fp3d_compositor.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_menu_startup.h"
#include "fp3d_realtime_settings_ui.h"
#include "fp3d_menu_demo.h"
#include "fp3d_main_menu_buttons.h"
#include "fp3d_save_preview.h"
#include "fp3d_multiplayer.h"
#include "fp3d_eos_directory_ui.h"
#include "fp3d_eos_rooms.h"
#include "fp3d_admission.h"
#include "fp3d_peer_inventory.h"
#include "fp3d_peer_scene.h"
#include "fp3d_modern_ui.h"
#include "fp3d_room_chat.h"
#include "fp3d_room_ui.h"
#include "fp3d_guest.h"
#include "fp3d_input.h"
#include "realtime_modal_input.h"
#include <ctime>
#include "fp3d_identity.h"
#include "json.h"
#include <sstream>
#include "cata_imgui.h"
#include "imgui/imgui.h"
#include "world_panel_style.h"
#endif
#include "game.h"
#include "gamemode.h"
#include "get_version.h"
#include "help.h"
#include "imgui_demo.h"
#include "input.h"
#include "loading_ui.h"
#include "localized_comparator.h"
#include "mapbuffer.h"
#include "mapsharing.h"
#include "messages.h"
#include "music.h"
#include "options.h"
#include "output.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "popup.h"
#include "realtime_game_save.h"
#include "safemode_ui.h"
#include "scenario.h"
#include "sdlsound.h"
#include "sdltiles.h"
#include "sounds.h"
#include "string_formatter.h"
#include "text_snippets.h"
#include "translation.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"
#include "title_menu_outline.h"
#include "ui_manager.h"
#include "ui_style_picker.h"
#include "wcwidth.h"
#include "worldfactory.h"

static const mod_id MOD_INFORMATION_dda( "dda" );
static const mod_id MOD_INFORMATION_dda_tutorial( "dda_tutorial" );

enum class main_menu_opts : int {
    MOTD = 0,
    NEWCHAR,
#if defined(TILES) && defined(ENABLE_FP3D)
    MULTIPLAYER,
#endif
    LOADCHAR,
    WORLD,
    TUTORIAL,
    SETTINGS,
#if defined(TILES) && defined(ENABLE_FP3D)
    MODERN_SETTINGS,
#endif
    HELP,
    CREDITS,
    QUIT,
    NUM_MENU_OPTS,
};

std::string main_menu::queued_world_to_load;
std::string main_menu::queued_save_id_to_load;
std::string main_menu::queued_world_for_new_character;

static int getopt( main_menu_opts o )
{
    return static_cast<int>( o );
}

static std::vector<std::string> character_templates()
{
    std::vector<std::string> result;
    for( std::string path : get_files_from_path( ".template", PATH_INFO::templatedir(), false,
            true ) ) {
        path.erase( path.size() - std::strlen( ".template" ) );
        path.erase( 0, path.find_last_of( "\\/" ) + 1 );
        result.push_back( path );
    }
    std::sort( result.begin(), result.end(), localized_compare );
    return result;
}

static int choose_character_template( const std::vector<std::string> &templates,
                                     const std::string &back )
{
    uilist menu;
    menu.text = _( "Choose a preset character template" );
    menu.border_color = c_white;
    int index = 0;
    for( const std::string &name : templates ) {
        menu.entries.emplace_back( index++, true, MENU_AUTOASSIGN, name );
    }
    menu.entries.emplace_back( index, true, 'q', back, c_yellow, c_yellow );
    menu.query();
    return menu.ret;
}

#if defined(TILES) && defined(ENABLE_FP3D)
extern std::unique_ptr<cataimgui::client> imclient;

static cata_path multiplayer_name_path()
{
    return PATH_INFO::config_dir_path() / "multiplayer_player_name.txt";
}

static std::string saved_multiplayer_name()
{
    std::string saved_name;
    read_from_file_optional( multiplayer_name_path(), [&]( std::istream & stream ) {
        std::getline( stream, saved_name );
    } );
    return fp3d_multiplayer::normalize_name( saved_name );
}

struct host_selection {
    std::string world;
    std::optional<save_t> character;
};

class multiplayer_preview : public cataimgui::window
{
    public:
        multiplayer_preview( const std::string &name, const std::optional<host_selection> &previous ) :
            cataimgui::window( fp3d_ui::text( "Multiplayer", "多人模式" ),
                              ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize ) {
            window_flags &= ~ImGuiWindowFlags_NoMove;
            saved_name = fp3d_multiplayer::normalize_name( name );
            std::copy( saved_name.begin(), saved_name.end(), player_name.begin() );
            for( const auto &[name, world] : world_generator->get_all_worlds() ) {
                if( world->simulation_settings().mode != world_simulation_mode::modern_realtime ) {
                    continue;
                }
                if( world->world_saves.empty() ) {
                    add_empty_world( name );
                }
                for( const save_t &save : world->world_saves ) {
                    if( MAP_SHARING::isSharing() && save.decoded_name() != MAP_SHARING::getUsername() ) {
                        continue;
                    }
                    saves.push_back( { name, name + " / " + save.decoded_name(), save } );
                }
            }
            // A cancelled creation/load recreates the panel. Restore by identity, never by list row.
            if( previous && fp3d_multiplayer::view().host ) {
                for( std::size_t i = 0; i < saves.size(); ++i ) {
                    if( saves[i].world == previous->world && saves[i].character == previous->character ) {
                        select_save( i );
                        return;
                    }
                }
                fp3d_multiplayer::choose_save( {} );
            }
        }

        bool back() {
            if( tunnel_help_open ) {
                tunnel_help_open = false;
                return false;
            }
            if( join_flow.reconnecting() ) {
                join_flow.cancel_reconnect();
                return false;
            }
            if( !join_flow.admitted.id.empty() ) {
                using fp3d_multiplayer::guest_escape;
                auto &world = join_flow.world_view;
                const auto route = fp3d_multiplayer::route_guest_escape( world.death_tick != 0 ||
                                   fp3d_multiplayer::chat::typing(), static_cast<bool>( world.menu ),
                [&] { return join_flow.cancel_work(); } );
                if( route == guest_escape::dismiss_overlay ) {
                    if( !world.inventory || !fp3d_modern_ui::close_realtime_popup( *world.menu ) ) {
                        world.menu.reset();
                        world.target.reset();
                    }
                } else if( route == guest_escape::open_menu ) {
                    guest_pause_requested = true;
                }
                return false;
            }
            if( join_flow.choosing ) {
                if( join_flow.waiting ) {
                    return false;
                }
                if( join_flow.mod_download.state() == fp3d_multiplayer::room_mods::stage::downloading ) {
                    join_flow.mod_download.cancel();
                    return false;
                }
                join_flow.mod_download = {};
                join_flow.error.clear();
                join_flow.failed = false;
                if( !join_flow.draft.empty() ) {
                    join_flow.draft.clear();
                    return false;
                }
                join_flow.choosing = false;
                return false;
            }
            if( save_picker_open ) {
                save_picker_open = false;
                return false;
            }
            if( fp3d_multiplayer::view().pending ) {
                fp3d_multiplayer::leave();
                return false;
            }
            if( fp3d_multiplayer::view().code.empty() ) {
                if( page != eos_page::browser ) {
                    reset_room_form();
                    fp3d_eos::forget_password();
                    return false;
                }
                return true;
            }
            fp3d_multiplayer::leave();
            reset_room_form();
            // The host key belongs to the active room until EOS confirms destruction.
            if( !fp3d_multiplayer::view().host ) {
                fp3d_eos::forget_password();
            }
            return false;
        }

        fp3d_multiplayer::admission_client join_flow;
        std::optional<character_type> create_guest;
        std::string resume_guest;
        bool cancelled = false;
        bool guest_pause_requested = false;
        bool guest_modal = false;
        std::optional<host_selection> launch;
        bool create_world = false;

        void open_world_creator() {
            // This dialog runs its own input loop. Hide the lobby until it returns.
            const on_out_of_scope restore( [&] {
                create_world = false;
                ui_manager::invalidate_all_ui_adaptors();
            } );
            const auto &room = fp3d_multiplayer::view();
            if( !room.host || room.pending || room.code.empty() ) {
                return;
            }
            const auto code = room.code;
            if( WORLD *world = world_generator->make_new_world( true, {}, true ) ) {
                add_empty_world( world->world_name );
                // The room can disappear during a nested dialog.
                const auto &current = fp3d_multiplayer::view();
                if( current.host && current.code == code ) {
                    select_save( saves.size() - 1 );
                }
            }
        }

        cataimgui::bounds get_bounds() override {
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float width = std::min( 1240.f, viewport->Size.x * .92f );
            return { -1.f, -1.f, width, std::min( 650.f, viewport->Size.y * .86f ) };
        }

        void draw() override {
            if( create_world || create_guest || !resume_guest.empty() ) {
                return;
            }
            if( !join_flow.admitted.id.empty() ) {
                if( !guest_modal ) {
                    join_flow.draw_world();
                }
                return;
            }
            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 16.f, 12.f ) );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 8.f, 6.f ) );
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2( 8.f, 8.f ) );
            ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 1.f );
            cataimgui::window::draw();
            ImGui::PopStyleVar( 4 );
        }

        void draw_controls() override {
            using namespace world_panel_style;
            // Extend the title screen's outlined controls to ImGui's table, radio
            // buttons and editable fields without changing the in-game HUD.
            ImGui::PushStyleColor( ImGuiCol_CheckMark, color( accent ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBgHovered, color( selected_row ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBgActive, color( primary ) );
            ImGui::PushStyleColor( ImGuiCol_Separator, color( divider ) );
            ImGui::PushStyleColor( ImGuiCol_TableHeaderBg, color( selected ) );
            ImGui::PushStyleColor( ImGuiCol_TableBorderLight, color( divider ) );
            ImGui::PushStyleColor( ImGuiCol_TableBorderStrong, color( divider ) );
            ImGui::PushStyleColor( ImGuiCol_TableRowBg, color( inset ) );
            ImGui::PushStyleColor( ImGuiCol_TableRowBgAlt, color( surface ) );
            const on_out_of_scope restore_colors( [] { ImGui::PopStyleColor( 9 ); } );
            if( join_flow.reconnecting() ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                    "Connection lost. Reconnecting to the same room and character for up to 30 seconds.",
                    "连接中断，正在尝试恢复原房间和角色，最多等待 30 秒。" ) );
                if( ImGui::Button( fp3d_ui::text( "Cancel [Esc]", "取消 [Esc]" ) ) ) {
                    join_flow.cancel_reconnect();
                }
                return;
            }
            const bool profile_ready = fp3d_multiplayer::has_saved_name( saved_name, player_name.data() );
            if( fp3d_multiplayer::view().code.empty() ) {
                ImGui::BeginDisabled( !profile_ready || fp3d_multiplayer::view().pending );
                using fp3d_multiplayer::method;
                const auto selection = fp3d_multiplayer::selected_method();
                if( ImGui::RadioButton( fp3d_ui::text( "EOS Rooms", "EOS 房间列表" ),
                                       selection == method::eos ) ) {
                    fp3d_multiplayer::select_method( method::eos );
                    fp3d_multiplayer::start();
                }
                ImGui::SameLine();
                if( ImGui::RadioButton( fp3d_ui::text( "LAN", "局域网" ), selection == method::lan ) ) {
                    fp3d_multiplayer::select_method( method::lan );
                }
                ImGui::SameLine();
                if( ImGui::RadioButton( fp3d_ui::text( "Direct IP", "IP 直连" ), selection == method::ip ) ) {
                    fp3d_multiplayer::select_method( method::ip );
                }
                ImGui::EndDisabled();
                if( fp3d_multiplayer::selected_method() == method::ip ) {
                    draw_tunnel_help();
                }
                ImGui::Separator();
            }
            const bool direct = fp3d_multiplayer::is_direct();
            const auto &lobby = fp3d_multiplayer::view();
            const bool in_room = !lobby.code.empty();
            const bool lan = fp3d_multiplayer::selected_method() == fp3d_multiplayer::method::lan;
            if( ( direct || in_room ) && page != eos_page::browser ) {
                reset_room_form();
            }
            if( !direct && !in_room && !lobby.pending && lobby.status == fp3d_eos::connection::unavailable &&
                lobby.error == fp3d_eos::issue::none ) {
                fp3d_multiplayer::start();
            }
            if( !direct && !in_room && page == eos_page::unlock && lobby.pending ) {
                password.fill( 0 );
            }
            if( !direct || lan ) {
                invalid_ip = false;
            }
            fp3d_lan::set_scanning( lan && profile_ready && !in_room && !lobby.pending &&
                                    lobby.status != fp3d_multiplayer::connection::unavailable );
            const auto rooms = lan ? fp3d_lan::rooms() : std::vector<fp3d_lan::discovered_room>();
            if( std::none_of( rooms.begin(), rooms.end(), [&]( const auto &room ) {
                return room.address == selected_lan_room;
            } ) ) {
                selected_lan_room.clear();
            }
            if( !in_room ) {
                save_picker_open = false;
                chosen_save = -1;
                received_preview.reset();
                preview.reset();
                thumbnail.reset();
            }
            const bool ready = !lobby.pending &&
                               ( lobby.status == fp3d_multiplayer::connection::connected ||
                                 lobby.status == fp3d_multiplayer::connection::authenticated ) &&
                               profile_ready;
            const std::array<const char *, 3> top = {
                fp3d_ui::text( "Join Room", "加入房间" ),
                lan ? fp3d_ui::text( "Refresh Rooms", "刷新房间" ) :
                direct ? fp3d_ui::text( "Reset", "重置连接" ) :
                fp3d_ui::text( "Retry connection", "重试连接" ),
                fp3d_ui::text( "Create Room", "创建房间" )
            };
            const std::array<const char *, 4> bottom = {
                fp3d_ui::text( "Edit", "编辑" ), fp3d_ui::text( "Delete", "删除" ),
                fp3d_ui::text( "Refresh", "刷新" ), fp3d_ui::text( "Cancel [Esc]", "取消 [Esc]" )
            };
            const ImGuiStyle &style = ImGui::GetStyle();
            const ImVec2 content = ImGui::GetContentRegionAvail();
            const bool side_by_side = content.x >= ImGui::GetFontSize() * 34.f;
            const float sidebar = side_by_side ?
                                  std::min( content.x * .32f, ImGui::GetFontSize() * 13.f ) : 0.f;
            const float width = side_by_side ? content.x - sidebar - style.ItemSpacing.x : content.x;
            if( !side_by_side ) {
                if( !in_room ) {
                    draw_player_name( false );
                    ImGui::Spacing();
                }
            } else {
                ImGui::BeginGroup();
            }
            const auto columns_for = [&]( const auto &labels ) {
                float min_width = 1.f;
                for( const char *label : labels ) {
                    min_width = std::max( min_width, ImGui::CalcTextSize( label ).x +
                                          2.f * style.FramePadding.x );
                }
                const int fit = static_cast<int>( ( width + style.ItemSpacing.x ) /
                                                 ( min_width + style.ItemSpacing.x ) );
                return std::clamp( fit, 1, static_cast<int>( labels.size() ) );
            };
            const int top_columns = columns_for( top );
            const int bottom_columns = columns_for( bottom );
            const int rows = !direct ? ( page == eos_page::browser ? 2 : 1 ) :
                             ( 3 + top_columns - 1 ) / top_columns +
                             ( 4 + bottom_columns - 1 ) / bottom_columns;

            const char *heading = in_room ? fp3d_ui::text( "Room", "房间" ) :
                                  page == eos_page::host ? fp3d_ui::text( "Create room", "创建房间" ) :
                                  page == eos_page::unlock ? fp3d_ui::text( "Private room", "私密房间" ) :
                                  page == eos_page::code ? fp3d_ui::text( "Join by code", "按房间码加入" ) :
                                  fp3d_ui::text( "Rooms", "房间列表" );
            ImGui::TextColored( color( accent ), "%s", heading );
            const float footer = ( in_room ? 1 : rows ) * ImGui::GetFrameHeightWithSpacing() + style.ItemSpacing.y;
            const float list_height = std::max( ImGui::GetTextLineHeightWithSpacing() * 4.f,
                                               ImGui::GetContentRegionAvail().y - footer );
            bool activate_eos_room = false;
            ImGui::PushStyleColor( ImGuiCol_ChildBg, color( inset ) );
            if( ImGui::BeginChild( "multiplayer-room-list", ImVec2( width, list_height ), true ) ) {
                ImGui::Spacing();
                if( in_room ) {
                    draw_room();
                    if( join_flow.mod_download.state() == fp3d_multiplayer::room_mods::stage::none ) {
                        draw_room_preview();
                    }
                    if( lobby.host && direct && !lan ) {
                        draw_local_addresses();
                    }
                    if( !side_by_side ) {
                        ImGui::Separator();
                        draw_members();
                    }
                } else if( lan ) {
                    if( profile_ready && !lobby.pending ) {
                        if( rooms.empty() ) {
                            ImGui::TextDisabled( "%s", fp3d_ui::text( "Scanning for local rooms…",
                                                 "正在查找局域网房间…" ) );
                        }
                        for( const auto &room : rooms ) {
                            ImGui::PushID( room.address.c_str() );
                            // Keep the row identity stable when the advertised head count changes.
                            const auto label = room.host + "###room";
                            if( ImGui::Selectable( label.c_str(), selected_lan_room == room.address ) ) {
                                selected_lan_room = room.address;
                            }
                            ImGui::PopID();
                        }
                    }
                } else if( direct ) {
                    ImGui::BeginDisabled( !profile_ready || lobby.pending );
                    ImGui::Checkbox( fp3d_ui::text( "Enable UDP with automatic TCP fallback",
                                     "启用 UDP 实时同步，失败时自动回退 TCP" ), &udp_enabled );
                    ImGui::Separator();
                    ImGui::TextColored( color( accent ), "%s", fp3d_ui::text( "Join", "加入房间" ) );
                    ImGui::SetNextItemWidth( -1.f );
                    if( ImGui::InputTextWithHint( "##direct-ip", fp3d_ui::text(
                            "IPv4 or domain, e.g. frp-fun.com:54978", "IPv4 或域名，如 frp-fun.com:54978" ),
                            ip_address.data(), ip_address.size() ) ) {
                        invalid_ip = false;
                    }
                    const auto port = [&]( const char *label, int &value ) {
                        ImGui::SetNextItemWidth( ImGui::GetFontSize() * 6 );
                        if( ImGui::InputInt( label, &value, 0, 0 ) ) {
                            invalid_ip = false;
                        }
                    };
                    port( fp3d_ui::text( "Public TCP port", "TCP 公网端口" ), join_port );
                    if( udp_enabled ) {
                        port( fp3d_ui::text( "Public UDP port", "UDP 公网端口" ), join_udp );
                        ImGui::SetNextItemWidth( -1.f );
                        if( ImGui::InputTextWithHint( "##udp-ip", fp3d_ui::text(
                                "UDP address (blank uses TCP host)", "独立 UDP 地址，留空沿用 TCP 地址" ),
                                udp_address.data(), udp_address.size() ) ) {
                            invalid_ip = false;
                        }
                    }
                    if( invalid_ip ) {
                        ImGui::TextWrapped( "%s", fp3d_ui::text(
                            "Check the address and port (1–65535). A port in the address overrides the field.",
                            "请检查地址和端口（1–65535）。地址中附带的端口优先。" ) );
                    }
                    ImGui::Separator();
                    ImGui::TextColored( color( accent ), "%s", fp3d_ui::text( "Host", "创建房间" ) );
                    port( fp3d_ui::text( "Local TCP port", "TCP 本地端口" ), host_port );
                    if( udp_enabled ) {
                        port( fp3d_ui::text( "Local UDP port", "UDP 本地端口" ), host_udp );
                        if( host_udp == 27581 ) {
                            ImGui::TextWrapped( "%s", fp3d_ui::text(
                                "UDP 27581 is reserved for LAN discovery.", "UDP 27581 已保留给局域网发现。" ) );
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::TextWrapped( "%s", fp3d_ui::text(
                        "A TCP tunnel alone works. Map UDP separately for real-time motion.",
                        "仅映射 TCP 也能联机。另行映射 UDP 可启用实时同步。" ) );
                } else {
                    activate_eos_room = draw_eos_rooms( ready );
                }
                if( !in_room && !profile_ready ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Save your player name to enable multiplayer.",
                                         "请先填写并保存玩家名称，再使用联机功能。" ) );
                }
                if( lobby.pending ) {
                    ImGui::TextDisabled( "%s", !direct && fp3d_eos::checking_password() ?
                                         fp3d_ui::text( "Verifying password…", "正在验证密码…" ) :
                                         fp3d_ui::text( "Working…", "处理中…" ) );
                }
                if( join_flow.recovery_failed && !in_room && !lobby.pending &&
                    lobby.error == fp3d_multiplayer::issue::none ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text(
                        "Could not restore the session. Check that the host is online and rejoin the room.",
                        "未能恢复原会话，请确认房主在线后重新加入房间。" ) );
                }
                if( lobby.error != fp3d_multiplayer::issue::none ) {
                    ImGui::TextWrapped( "%s", lobby_error( lobby.error ) );
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();

            const auto buttons = [&]( const auto &labels, int columns, bool has_cancel ) {
                const float button_width = std::max( 1.f,
                                           ( width - ( columns - 1 ) * style.ItemSpacing.x ) / columns );
                for( size_t i = 0; i < labels.size(); ++i ) {
                    if( i % columns != 0 ) {
                        ImGui::SameLine();
                    }
                    const bool cancel = has_cancel && i + 1 == labels.size();
                    bool enabled = cancel && ( direct || !lobby.pending );
                    if( !has_cancel && profile_ready && !lobby.pending ) {
                        if( i == 0 ) {
                            enabled = ready && ( !lan || !selected_lan_room.empty() );
                        } else if( i == 1 ) {
                            enabled = lan || lobby.status == fp3d_multiplayer::connection::unavailable ||
                                      lobby.error != fp3d_multiplayer::issue::none;
                        } else if( i == 2 ) {
                            enabled = ready && ( !direct || lan || ( host_port > 0 && host_port <= 65535 &&
                                      ( !udp_enabled || ( host_udp > 0 && host_udp <= 65535 && host_udp != 27581 ) ) ) );
                        }
                    }
                    ImGui::BeginDisabled( !enabled );
                    ImGui::PushStyleColor( ImGuiCol_Button, color( cancel ? primary : selected ) );
                    ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color( cancel ? primary_hover : selected ) );
                    ImGui::PushStyleColor( ImGuiCol_ButtonActive, color( cancel ? primary : selected ) );
                    ImGui::PushStyleColor( ImGuiCol_Border, color( cancel ? accent : divider ) );
                    if( ImGui::Button( labels[i], ImVec2( button_width, 0.f ) ) ) {
                        if( cancel ) {
                            cancelled = back();
                        } else if( !has_cancel && i == 0 ) {
                            if( direct && !lan ) {
                                const auto tcp = fp3d_lan::parse_server( ip_address.data(), join_port );
                                const auto udp = fp3d_lan::parse_server( udp_address[0] ? udp_address.data() :
                                                 "localhost", join_udp );
                                invalid_ip = !tcp || ( udp_enabled && !udp );
                                if( !invalid_ip ) {
                                    fp3d_lan::configure( { udp_enabled, udp ? udp->port : fp3d_lan::default_port,
                                                           udp_enabled && udp_address[0] ? udp->ip : "" } );
                                    fp3d_multiplayer::join( tcp->ip + ":" + std::to_string( tcp->port ), saved_name );
                                }
                            } else {
                                fp3d_multiplayer::join( selected_lan_room, saved_name );
                            }
                        } else if( !has_cancel && i == 1 ) {
                            if( lan ) {
                                fp3d_lan::refresh_scan();
                            } else {
                                fp3d_multiplayer::start();
                            }
                        } else if( !has_cancel && i == 2 ) {
                            if( direct && !lan ) {
                                fp3d_lan::configure( { udp_enabled, static_cast<std::uint16_t>( host_udp ), {} } );
                            }
                            fp3d_multiplayer::create( saved_name, lan ? fp3d_lan::default_port :
                                                      static_cast<std::uint16_t>( host_port ) );
                        }
                    }
                    ImGui::PopStyleColor( 4 );
                    ImGui::EndDisabled();
                }
            };
            if( in_room ) {
                ImGui::BeginDisabled( lobby.pending );
                const bool transferring = join_flow.mod_download.state() ==
                                           fp3d_multiplayer::room_mods::stage::downloading;
                const bool leaving = ImGui::Button( transferring ?
                                                     fp3d_ui::text( "Cancel download [Esc]", "取消下载 [Esc]" ) :
                                                     join_flow.choosing ? fp3d_ui::text( "Back [Esc]", "返回 [Esc]" ) :
                                                     fp3d_ui::text( "Leave room [Esc]", "离开房间 [Esc]" ) );
                ImGui::EndDisabled();
                if( leaving ) {
                    save_picker_open = false;
                    back();
                } else {
                    draw_enter_button( width );
                }
            } else if( !direct ) {
                draw_eos_footer( width, ready, activate_eos_room );
            } else {
                buttons( top, top_columns, false );
                buttons( bottom, bottom_columns, true );
            }
            if( side_by_side ) {
                ImGui::EndGroup();
                ImGui::SameLine();
                ImGui::PushStyleColor( ImGuiCol_ChildBg, color( inset ) );
                ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 12.f, 12.f ) );
                if( ImGui::BeginChild( "multiplayer-player-profile", ImVec2( sidebar, content.y ), true ) ) {
                    if( in_room ) {
                        draw_members();
                    } else {
                        draw_player_name( true );
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor();
            }
        }

    private:
        struct save_entry {
            std::string world;
            std::string label;
            std::optional<save_t> character;
        };
        std::vector<save_entry> saves;
        std::array<char, 97> player_name{};
        std::array<char, 32> room_code{};
        std::array<char, 264> ip_address{};
        std::array<char, 264> udp_address{};
        int join_port = fp3d_lan::default_port;
        int join_udp = fp3d_lan::default_port;
        int host_udp = fp3d_lan::default_port;
        bool udp_enabled = true;
        bool tunnel_help_open = false;
        bool invalid_ip = false;
        std::string selected_lan_room;
        int host_port = fp3d_lan::default_port;
        std::string saved_name;
        int chosen_save = -1;
        bool show_characters = false;
        bool save_picker_open = false;
        std::shared_ptr<const std::string> received_preview;
        std::optional<fp3d_save_preview::room_preview> preview;
        SDL_Texture_Ptr thumbnail;

        static const char *lobby_error( fp3d_multiplayer::issue error ) {
            using fp3d_multiplayer::issue;
            switch( error ) {
                case issue::setup: return fp3d_multiplayer::is_direct() ?
                    fp3d_ui::text( "Direct IP is unavailable on this build.", "此版本暂不支持 IP 直连。" ) :
                    fp3d_ui::text( "EOS is not configured.", "尚未配置 EOS 联机。" );
                case issue::not_found: return fp3d_multiplayer::is_direct() ?
                    fp3d_ui::text( "Room not found. Check the IP, port and host firewall.",
                                   "连不上房间，请检查 IP、端口及房主防火墙。" ) :
                    fp3d_ui::text( "Room not found. Check the code.", "找不到房间，请核对房间码。" );
                case issue::full: return fp3d_ui::text( "This room is full.", "房间已满。" );
                case issue::kicked: return fp3d_ui::text( "The host kicked you from the room.", "你已被房主踢出房间。" );
                case issue::closed: return fp3d_ui::text( "The room has closed.", "房间已关闭。" );
                case issue::service: return fp3d_multiplayer::is_direct() ?
                    fp3d_ui::text( "Direct connection failed. Check whether the requested port is available.",
                                   "直连失败，请检查建房端口是否已被占用。" ) :
                    fp3d_ui::text( "Lobby request failed. Try again.", "大厅请求失败，请重试。" );
                case issue::room_timeout: return fp3d_ui::text(
                            "Room connection timed out. Check your network and retry.",
                            "房间连接超时，请检查网络后重试。" );
                case issue::identity_in_use: return fp3d_ui::text(
                            "This player is already connected. Leave the room on the other client first.",
                            "此玩家已在房间中，请先在另一端离开房间。" );
                case issue::none: return "";
            }
            return "";
        }

        void add_empty_world( const std::string &name ) {
            saves.push_back( { name, name + fp3d_ui::text( " / New character", " / 新建角色" ),
                               std::nullopt } );
        }

        void select_save( std::size_t index ) {
            chosen_save = static_cast<int>( index );
            save_picker_open = false;
            const auto &entry = saves[index];
            const WORLD *world = world_generator->get_world( entry.world );
            if( !world ) {
                chosen_save = -1;
                preview.reset();
                thumbnail.reset();
                fp3d_multiplayer::choose_save( {} );
                return;
            }
            preview = fp3d_save_preview::for_room( *world, entry.character );
            thumbnail = preview->texture();
            fp3d_multiplayer::choose_save( entry.world, preview->encode() );
        }

        void draw_local_addresses() {
            const std::string local = fp3d_lan::addresses();
            if( !local.empty() ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Local addresses (share the one on your LAN):",
                                    "本机地址（分享和朋友在同一局域网的那条）：" ) );
                ImGui::TextUnformatted( local.c_str() );
                if( ImGui::Button( fp3d_ui::text( "Copy local addresses", "复制本机地址" ) ) ) {
                    ImGui::SetClipboardText( local.c_str() );
                }
            }
        }

        enum class eos_page { browser, host, unlock, code };
        eos_page page = eos_page::browser;
        std::array<char, 97> room_name{};
        std::array<char, 97> password{};
        bool private_room = false;
        bool focus_password = false;
        std::string selected_room;
        std::string selected_title;

        void reset_room_form() {
            password.fill( 0 );
            room_name.fill( 0 );
            private_room = false;
            focus_password = false;
            page = eos_page::browser;
        }

        void draw_password() {
            ImGui::TextUnformatted( fp3d_ui::text( "Room password", "房间密码" ) );
            if( std::exchange( focus_password, false ) ) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::SetNextItemWidth( -1.f );
            ImGui::InputTextWithHint( "##room-password", fp3d_ui::text( "Enter the password", "请输入房间密码" ),
                                      password.data(), password.size(),
                                      ImGuiInputTextFlags_Password | ImGuiInputTextFlags_NoUndoRedo );
        }

        // Dispatch only after the table closes, through the same action as Join room.
        bool draw_eos_rooms( bool ready ) {
            using namespace world_panel_style;
            using fp3d_ui::text;
            const auto &lobby = fp3d_multiplayer::view();
            const auto error = fp3d_eos::room_error();
            if( error == fp3d_eos::access_error::denied ) {
                ImGui::TextWrapped( "%s", text( "Incorrect password. Please try again.", "房间密码错误，请重新输入。" ) );
            } else if( error == fp3d_eos::access_error::timed_out ) {
                ImGui::TextWrapped( "%s", text( "The host did not respond in time.", "房主验证超时，请重试。" ) );
            } else if( error == fp3d_eos::access_error::invalid_settings ) {
                ImGui::TextWrapped( "%s", text( "Check the room name and password.", "请检查房间名称和密码。" ) );
            } else if( error == fp3d_eos::access_error::password_required ) {
                ImGui::TextWrapped( "%s", text( "This room requires a password.", "此房间为私密房间，请输入密码。" ) );
                if( page == eos_page::browser ) {
                    page = eos_page::unlock;
                    focus_password = true;
                }
            }
            if( page == eos_page::browser ) {
                if( lobby.status == fp3d_eos::connection::unavailable ||
                    lobby.status == fp3d_eos::connection::connecting ) {
                    ImGui::TextDisabled( "%s", lobby.status == fp3d_eos::connection::connecting ?
                                         text( "Connecting to EOS…", "正在连接 EOS…" ) :
                                         text( "EOS disconnected", "EOS 未连接" ) );
                    return false;
                }
                bool activate = false;
                const auto &list = fp3d_eos::browse_rooms();
                if( !list.find( selected_room ) ) {
                    selected_room.clear();
                }
                if( list.failed ) {
                    ImGui::TextWrapped( "%s", text( "Refresh failed. Retrying…", "刷新失败，正在重试…" ) );
                } else if( list.busy || !list.scanned ) {
                    ImGui::TextDisabled( "%s", text( "Finding EOS rooms…", "正在查找 EOS 房间…" ) );
                } else if( list.rooms.empty() ) {
                    ImGui::TextDisabled( "%s", text( "No rooms yet. Create a room to play.", "暂时没有房间，可以创建房间。" ) );
                } else {
                    ImGui::TextDisabled( text( "%u rooms · Auto-refresh", "%u 个房间 · 自动刷新" ),
                                         static_cast<unsigned>( list.rooms.size() ) );
                }
                const bool needs_message = lobby.pending || lobby.error != fp3d_eos::issue::none ||
                                           !ready || join_flow.recovery_failed;
                const float height = std::max( ImGui::GetFrameHeight() * 2,
                                               ImGui::GetContentRegionAvail().y -
                                               ( needs_message ? ImGui::GetFrameHeightWithSpacing() : 0.f ) );
                ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, ImVec2( 10.f, 6.f ) );
                if( ImGui::BeginTable( "##eos-browser", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                       ImGuiTableFlags_PadOuterX | ImGuiTableFlags_BordersInnerH, ImVec2( -1.f, height ) ) ) {
                    const float size = ImGui::GetFontSize();
                    ImGui::TableSetupScrollFreeze( 0, 1 );
                    ImGui::TableSetupColumn( text( "Room name", "房间名称" ), ImGuiTableColumnFlags_WidthStretch );
                    ImGui::TableSetupColumn( text( "Players", "房间人数" ), ImGuiTableColumnFlags_WidthFixed, size * 5.f );
                    ImGui::TableSetupColumn( text( "Access", "类型" ), ImGuiTableColumnFlags_WidthFixed, size * 4.f );
                    ImGui::TableHeadersRow();
                    for( const auto &row : list.rooms ) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::PushID( row.code.c_str() );
                        const ImVec2 pos = ImGui::GetCursorScreenPos();
                        ImGui::BeginDisabled( row.full() || lobby.pending );
                        const bool was_selected = selected_room == row.code;
                        if( title_menu_outline::selectable( "##pick", was_selected,
                                ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick,
                                ImVec2( 0.f, size ) ) ) {
                            // An automatic refresh can put a different room under the second click.
                            activate = was_selected && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left );
                            selected_room = row.code;
                        }
                        if( ImGui::IsItemHovered() ) {
                            ImGui::SetTooltip( "%s", row.title.c_str() );
                        }
                        ImGui::SetCursorScreenPos( pos );
                        ImGui::TextUnformatted( row.title.c_str() );
                        ImGui::TableNextColumn();
                        ImGui::Text( "%u/%u", row.players, row.capacity );
                        ImGui::TableNextColumn();
                        ImGui::TextColored( row.locked ? color( accent ) : ImGui::GetStyleColorVec4( ImGuiCol_Text ), "%s",
                                            row.locked ? text( "Private", "私密" ) : text( "Public", "公开" ) );
                        ImGui::EndDisabled();
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::PopStyleVar();
                return activate;
            }

            ImGui::BeginDisabled( !ready );
            ImGui::PushStyleColor( ImGuiCol_FrameBg, color( selected ) );
            if( page == eos_page::host ) {
                ImGui::TextUnformatted( text( "Room name", "房间名称" ) );
                ImGui::SetNextItemWidth( -1.f );
                ImGui::InputTextWithHint( "##room-title", fp3d_eos::default_title( saved_name ).c_str(),
                                          room_name.data(), room_name.size() );
                if( ImGui::RadioButton( text( "Public", "公开" ), !private_room ) ) {
                    private_room = false;
                    password.fill( 0 );
                }
                ImGui::SameLine();
                if( ImGui::RadioButton( text( "Private", "私密" ), private_room ) ) {
                    private_room = true;
                }
                if( private_room ) {
                    draw_password();
                    ImGui::TextWrapped( "%s", text( "The room is listed. A password is required to join.",
                                        "私密房间仍会显示在列表中，加入时需要密码。" ) );
                }
            } else if( page == eos_page::code ) {
                ImGui::SetNextItemWidth( -1.f );
                ImGui::InputTextWithHint( "##room-code", text( "Enter room code", "输入房间码" ),
                                          room_code.data(), room_code.size() );
                draw_password();
                ImGui::TextDisabled( "%s", text( "Leave blank for public rooms.", "公开房间无需填写密码。" ) );
            } else {
                ImGui::TextWrapped( "%s", selected_title.c_str() );
                draw_password();
            }
            ImGui::PopStyleColor();
            ImGui::EndDisabled();
            return false;
        }

        void draw_eos_footer( float width, bool ready, bool activate ) {
            using fp3d_ui::text;
            const auto &room = fp3d_multiplayer::view();
            const bool busy = room.pending;
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            const float half = ( width - gap ) / 2;
            if( page != eos_page::browser ) {
                const bool host = page == eos_page::host;
                const bool code = page == eos_page::code;
                const bool needs_password = host ? private_room : !code;
                const auto address = code ? fp3d_eos::normalize_code( room_code.data() ) : selected_room;
                ImGui::BeginDisabled( !ready || ( !host && address.empty() ) ||
                                      ( needs_password && !fp3d_eos::valid_password( password.data() ) ) );
                if( ImGui::Button( host ? text( "Create room", "创建房间" ) : text( "Join room", "加入房间" ),
                                   ImVec2( half, 0 ) ) ) {
                    if( host ) {
                        fp3d_multiplayer::host_eos( saved_name, room_name.data(), private_room, password.data() );
                    } else {
                        fp3d_multiplayer::enter_eos( address, saved_name, password.data() );
                    }
                    password.fill( 0 );
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled( busy );
                if( ImGui::Button( text( "Back [Esc]", "返回 [Esc]" ), ImVec2( half, 0 ) ) ) {
                    back();
                }
                ImGui::EndDisabled();
                return;
            }
            const bool offline = room.status == fp3d_eos::connection::unavailable;
            const auto &browser = fp3d_eos::browse_rooms();
            const auto *row = browser.find( selected_room );
            const ImVec2 button( std::max( 1.f, ( width - 2 * gap ) / 3 ), 0.f );
            const bool can_join = ready && row && !row->full();
            ImGui::BeginDisabled( !can_join );
            if( ( ImGui::Button( text( "Join room", "加入房间" ), button ) || activate ) && can_join ) {
                selected_title = row->title;
                if( row->locked ) {
                    page = eos_page::unlock;
                    focus_password = true;
                    fp3d_eos::forget_password();
                } else {
                    fp3d_multiplayer::enter_eos( row->code, saved_name, {} );
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            const int cooldown = offline ? 0 : browser.refresh_seconds();
            std::string label = offline ? text( "Reconnect", "重试连接" ) : text( "Refresh", "刷新房间" );
            if( cooldown > 0 ) {
                label += " (" + std::to_string( cooldown ) + "s)";
            }
            label += "###eos_refresh";
            ImGui::BeginDisabled( busy || room.status == fp3d_eos::connection::connecting ||
                                  ( !offline && ( browser.busy || cooldown > 0 ) ) );
            if( ImGui::Button( label.c_str(), button ) ) {
                if( offline ) {
                    fp3d_multiplayer::start();
                } else {
                    fp3d_eos::browse_rooms( true );
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled( !ready );
            if( ImGui::Button( text( "Create room", "创建房间" ), button ) ) {
                fp3d_eos::forget_password();
                page = eos_page::host;
            }
            if( ImGui::Button( text( "Join by code", "按房间码加入" ), ImVec2( half, 0 ) ) ) {
                fp3d_eos::forget_password();
                page = eos_page::code;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled( busy );
            if( ImGui::Button( text( "Cancel [Esc]", "取消 [Esc]" ), ImVec2( half, 0 ) ) ) {
                cancelled = back();
            }
            ImGui::EndDisabled();
        }

        void draw_enter_button( float width ) {
            const auto &lobby = fp3d_multiplayer::view();
            if( join_flow.choosing ) {
                using fp3d_multiplayer::room_mods::stage;
                using namespace world_panel_style;
                auto &mods = join_flow.mod_download;
                if( mods.state() == stage::offered || mods.state() == stage::failed ) {
                    const bool retry = mods.state() == stage::failed;
                    const char *name = retry ? fp3d_ui::text( "Retry", "重试" ) :
                                       fp3d_ui::text( "Download & join", "下载并加入" );
                    if( ImGui::GetItemRectSize().x + ImGui::CalcTextSize( name ).x +
                        2 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x <= width ) {
                        ImGui::SameLine();
                    }
                    ImGui::PushStyleColor( ImGuiCol_Button, color( primary ) );
                    ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color( primary_hover ) );
                    ImGui::PushStyleColor( ImGuiCol_Border, color( accent ) );
                    if( ImGui::Button( name ) ) {
                        if( retry ) {
                            join_flow.choosing = false;
                            join_flow.request();
                        } else {
                            mods.start();
                        }
                    }
                    ImGui::PopStyleColor( 3 );
                }
                return;
            }
            const auto *label = lobby.host ? fp3d_ui::text( "Start game", "开始游戏" ) :
                                fp3d_ui::text( "Join game", "加入游戏" );
            const auto &style = ImGui::GetStyle();
            const float button_width = std::max( ImGui::GetFontSize() * 8.f,
                                                 ImGui::CalcTextSize( label ).x + 2.f * style.FramePadding.x );
            if( ImGui::GetItemRectSize().x + style.ItemSpacing.x + button_width <= width ) {
                ImGui::SameLine();
            }
            const bool host_ready = chosen_save >= 0 && !save_picker_open && !create_world;
            ImGui::BeginDisabled( lobby.pending || !( lobby.host ? host_ready : join_flow.can_join() ) );
            if( ImGui::Button( label, ImVec2( button_width, 0.f ) ) ) {
                if( lobby.host ) {
                    const auto &entry = saves[chosen_save];
                    launch = host_selection{ entry.world, entry.character };
                } else {
                    show_characters = false;
                    join_flow.request();
                }
            }
            ImGui::EndDisabled();
        }


        void draw_room_preview() {
            const auto &room = fp3d_multiplayer::view();
            if( !room.host && received_preview != join_flow.save_preview ) {
                received_preview = join_flow.save_preview;
                preview = received_preview ? fp3d_save_preview::room_preview::decode( *received_preview ) :
                          std::nullopt;
                thumbnail = preview ? preview->texture() : SDL_Texture_Ptr{};
            }
            if( !preview || ( !room.host && room.save_label != preview->world ) ) {
                return;
            }
            ImGui::Separator();
            const bool wide = ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize() * 28.f;
            ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, ImVec2( ImGui::GetFontSize() * .4f, 4.f ) );
            const bool visible = ImGui::BeginTable( "##room-preview", wide ? 2 : 1,
                                                   ImGuiTableFlags_SizingStretchSame );
            ImGui::PopStyleVar();
            if( !visible ) {
                return;
            }
            ImGui::TableNextColumn();
            if( thumbnail ) {
                const auto &info = *preview;
                const float width = ImGui::GetContentRegionAvail().x;
                const float scale = std::min( width / info.width, 240.f / info.height );
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( width - info.width * scale ) * .5f );
                ImGui::Image( reinterpret_cast<ImTextureID>( thumbnail.get() ),
                              ImVec2( info.width * scale, info.height * scale ) );
            } else {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "No save screenshot.", "暂无存档截图。" ) );
            }
            if( !preview->character.empty() ) {
                ImGui::TextWrapped( fp3d_ui::text( "Character: %s", "角色：%s" ), preview->character.c_str() );
            }
            ImGui::TableNextColumn();
            preview->draw_details();
            ImGui::EndTable();
        }

        void draw_mod_download() const {
            using fp3d_multiplayer::room_mods::stage;
            using fp3d_ui::text;
            using namespace world_panel_style;
            const auto &mods = join_flow.mod_download;
            const auto size_label = []( size_t bytes ) {
                if( bytes < 1024 ) {
                    return std::to_string( bytes ) + " B";
                }
                return bytes < 1024 * 1024 ? string_format( "%.1f KiB", bytes / 1024.0 ) :
                       string_format( "%.2f MiB", bytes / ( 1024.0 * 1024.0 ) );
            };
            ImGui::TextColored( color( accent ), "%s  %d", text( "Missing mods", "缺少的模组" ),
                                static_cast<int>( mods.list().size() ) );
            if( mods.state() == stage::checking ) {
                ImGui::TextDisabled( "%s", text( "Checking sizes with host…", "正在向房主查询模组大小…" ) );
            } else if( mods.state() == stage::failed ) {
                ImGui::TextWrapped( "%s", mods.error().c_str() );
            } else if( mods.state() == stage::downloading ) {
                const auto label = size_label( mods.progress() ) + " / " + size_label( mods.total() );
                ImGui::PushStyleColor( ImGuiCol_PlotHistogram, color( primary ) );
                ImGui::ProgressBar( static_cast<float>( mods.progress() ) / mods.total(), ImVec2( -1.f, 0 ),
                                    label.c_str() );
                ImGui::PopStyleColor();
            } else {
                ImGui::TextWrapped( "%s", text( "Only download from a trusted host. Installs in your mods folder and keeps existing files.",
                                    "请只从信任的房主下载。模组将保存在你的 mods 目录中，已有文件会保留。" ) );
                ImGui::TextColored( color( accent ), "%s  %s", text( "Total", "合计" ),
                                    size_label( mods.total() ).c_str() );
            }
            ImGui::Spacing();
            if( ImGui::BeginTable( "##room-mods", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH ) ) {
                ImGui::TableSetupColumn( text( "Mod", "模组名称" ), ImGuiTableColumnFlags_WidthStretch );
                ImGui::TableSetupColumn( text( "Size", "大小" ), ImGuiTableColumnFlags_WidthFixed,
                                         ImGui::GetFontSize() * 7.f );
                ImGui::TableHeadersRow();
                for( const auto &mod : mods.list() ) {
                    ImGui::TableNextColumn();
                    ImGui::TextWrapped( "%s", mod.name.c_str() );
                    if( mod.id != mod.name ) {
                        ImGui::TextDisabled( "%s", mod.id.c_str() );
                    }
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( mod.size ? size_label( mod.size ).c_str() :
                                            mods.state() == stage::failed ? text( "Unavailable", "无法提供" ) : "…" );
                }
                ImGui::EndTable();
            }
        }

        void draw_room() {
            const auto &lobby = fp3d_multiplayer::view();
            if( !lobby.host && join_flow.choosing ) {
                if( join_flow.waiting ) {
                    ImGui::TextUnformatted( fp3d_ui::text( "Waiting for host...", "等待房主确认…" ) );
                    return;
                }
                if( join_flow.mod_download.state() != fp3d_multiplayer::room_mods::stage::none ) {
                    draw_mod_download();
                    return;
                }
                const auto &error = join_flow.error;
                if( join_flow.failed || !error.empty() ) {
                    const char *reason = error == "delete_failed" ?
                        fp3d_ui::text( "Cannot delete this character. It may be online or unavailable.",
                                       "无法删除，该角色可能在线或存档不可用。" ) :
                        error == "origin" ?
                        fp3d_ui::text( "No original spawn recorded. Choose another location.",
                                       "该世界未记录原始出生点，请重新选择。" ) :
                        error == "space" ?
                        fp3d_ui::text( "No safe loaded tile within 3 tiles. Choose another location.",
                                       "3 格内没有已加载的安全位置，请重新选择。" ) :
                        error == "incompatible" ?
                        fp3d_ui::text( "Different protocol, save format or game data.",
                                       "联机协议、存档版本或游戏数据不一致。" ) :
                        error == "occupied" ?
                        fp3d_ui::text( "Saved location unavailable. Ask the host to check it.",
                                       "原位置不可用，请房主检查该位置。" ) :
                        error == "save" ?
                        fp3d_ui::text( "The host could not save the character.", "房主保存角色失败。" ) :
                        error == "scenario_unavailable" ?
                        fp3d_ui::text( "The scenario is unavailable or locked on the host.",
                                       "房主端未启用或未解锁所选场景。" ) :
                        error == "profession_unavailable" ?
                        fp3d_ui::text( "The profession is locked on the host or unavailable for this scenario.",
                                       "房主端未解锁该职业，或当前场景不允许该职业。" ) :
                        error == "trait_unavailable" ?
                        fp3d_ui::text( "A selected trait is unavailable for this character on the host.",
                                       "房主端不允许此角色选择其中一项特性或变异。" ) :
                        error == "trait_conflict" ?
                        fp3d_ui::text( "Conflicting traits or unmet mutation prerequisites.",
                                       "特性存在冲突，或未满足变异的前置条件。" ) :
                        error == "trait_limit" ?
                        fp3d_ui::text( "Trait points exceed the room limit.", "特性点数超过房间上限。" ) :
                        error == "invalid" ?
                        fp3d_ui::text( "Character rejected by host rules.", "角色未通过房主规则校验。" ) :
                        fp3d_ui::text( "Could not load character. Try again.", "角色载入失败，请重试。" );
                    ImGui::TextWrapped( "%s", reason );
                }
                if( !join_flow.draft.empty() ) {
                    ImGui::TextUnformatted( fp3d_ui::text( "Choose spawn location", "选择出生位置" ) );
                    ImGui::Separator();
                    if( ImGui::Button( fp3d_ui::text( "World spawn", "在世界出生点出生" ), ImVec2( -1.f, 0.f ) ) ) {
                        join_flow.enter( "origin" );
                    }
                    if( ImGui::Button( fp3d_ui::text( "Near host (within 3 tiles)", "在房主角色附近出生（3 格内）" ),
                                       ImVec2( -1.f, 0.f ) ) ) {
                        join_flow.enter( "host" );
                    }
                    return;
                }
                ImGui::TextUnformatted( fp3d_ui::text( "Choose character", "选择角色" ) );
                ImGui::Separator();
                if( ImGui::Button( fp3d_ui::text( "Create new character", "创建新角色" ), ImVec2( -1.f, 0.f ) ) ) {
                    join_flow.error.clear();
                    join_flow.failed = false;
                    create_guest = character_type::CUSTOM;
                }
                if( ImGui::Button( fp3d_ui::text( "Use a preset character", "使用预设角色" ),
                                   ImVec2( -1.f, 0.f ) ) ) {
                    join_flow.error.clear();
                    join_flow.failed = false;
                    create_guest = character_type::TEMPLATE;
                }
                ImGui::BeginDisabled( join_flow.characters.empty() );
                if( ImGui::Button( fp3d_ui::text( "Continue existing character", "继续已有角色" ),
                                   ImVec2( -1.f, 0.f ) ) ) {
                    show_characters = !show_characters;
                }
                ImGui::EndDisabled();
                if( show_characters ) {
                    for( const auto &row : join_flow.characters ) {
                        ImGui::PushID( row.id.c_str() );
                        ImGui::Separator();
                        const std::time_t stamp = static_cast<std::time_t>( row.last_played );
                        char date[32] = {};
                        if( const auto *when = std::localtime( &stamp ) ) {
                            std::strftime( date, sizeof( date ), "%Y-%m-%d %H:%M", when );
                        }
                        ImGui::TextUnformatted( date );
                        ImGui::TextWrapped( "%s / %s  (%.1f, %.1f, %d)  %s", row.name.c_str(),
                                            row.profession.c_str(), row.x, row.y, row.z,
                                            row.awaiting_respawn ? fp3d_ui::text( "Awaiting respawn", "等待重生" ) :
                                            fp3d_ui::text( "Alive", "存活" ) );
                        if( ImGui::Button( fp3d_ui::text( "Continue", "继续" ) ) ) {
                            resume_guest = row.id;
                        }
                        ImGui::SameLine();
                        const char *confirm = fp3d_ui::text( "Delete character?", "删除角色？" );
                        if( ImGui::Button( fp3d_ui::text( "Delete", "删除" ) ) ) {
                            ImGui::OpenPopup( confirm );
                        }
                        if( ImGui::BeginPopupModal( confirm, nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
                            ImGui::Text( fp3d_ui::text( "Permanently delete %s from this world?",
                                                       "永久删除此世界中的角色「%s」？" ), row.name.c_str() );
                            if( ImGui::Button( fp3d_ui::text( "Cancel", "取消" ) ) ||
                                ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
                                ImGui::CloseCurrentPopup();
                            }
                            ImGui::SameLine();
                            if( ImGui::Button( fp3d_ui::text( "Confirm deletion", "确认删除" ) ) ) {
                                join_flow.delete_character( row.id );
                                ImGui::CloseCurrentPopup();
                            }
                            ImGui::EndPopup();
                        }
                        ImGui::PopID();
                    }
                }
                return;
            }
            if( lobby.host ) {
                const char *label = chosen_save >= 0 ? saves[chosen_save].label.c_str() :
                                    fp3d_ui::text( "Select a Modern Real-Time save", "选择现代实时存档" );
                const auto toggle = std::string( save_picker_open ? "▲ " : "▼ " ) +
                                    label + "###realtime-room-save";
                ImGui::BeginDisabled( lobby.pending );
                if( ImGui::Button( toggle.c_str(), ImVec2( -1.f, 0.f ) ) ) {
                    save_picker_open = !save_picker_open;
                }
                if( save_picker_open ) {
                    const float row_height = ImGui::GetTextLineHeightWithSpacing();
                    const float height = row_height * static_cast<float>(
                                             std::min<size_t>( saves.size() + 1, 6 ) ) +
                                         2.f * ImGui::GetStyle().WindowPadding.y;
                    if( ImGui::BeginChild( "##realtime-room-save-list", ImVec2( 0.f, height ), true ) ) {
                        if( ImGui::IsWindowAppearing() ) {
                            ImGui::SetScrollY( 0.f );
                        }
                        if( ImGui::Selectable( fp3d_ui::text( "Create new world", "创建新世界" ) ) ) {
                            save_picker_open = false;
                            create_world = true;
                        }
                        for( std::size_t index = 0; index < saves.size(); ++index ) {
                            ImGui::PushID( static_cast<int>( index ) );
                            if( ImGui::Selectable( saves[index].label.c_str(),
                                                   chosen_save == static_cast<int>( index ) ) ) {
                                select_save( index );
                            }
                            ImGui::PopID();
                        }
                    }
                    ImGui::EndChild();
                }
                ImGui::EndDisabled();
                if( saves.empty() && !save_picker_open ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Create a world from the menu above.",
                                         "暂无现代实时存档，可从上方菜单创建新世界。" ) );
                }
                if( chosen_save >= 0 && !save_picker_open ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text(
                        "Guests can download supported mods enabled in this save from your computer.",
                        "开局后，访客可从你的电脑下载此存档启用且支持传输的模组。" ) );
                }
            } else {
                if( !lobby.members.empty() &&
                    lobby.members.front().connection_id.empty() ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Syncing host details. If this persists, check that both PCs use the same updated build.",
                                        "正在同步房主信息。若一直未完成，请确认双方使用同一修复版。" ) );
                } else if( join_flow.selected_save().empty() ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Waiting for the host to select a save.", "等待房主选择存档。" ) );
                } else {
                    ImGui::TextWrapped( "%s", join_flow.selected_save().c_str() );
                    if( !join_flow.ready() ) {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "Waiting for the host to enter the game.", "等待房主进入游戏。" ) );
                    }
                }
                if( join_flow.failed ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Could not load characters. Retry joining.",
                                        "无法加载角色，请重新加入。" ) );
                } else if( join_flow.waiting ) {
                    ImGui::TextDisabled( "%s", fp3d_ui::text( "Loading characters…", "正在获取角色…" ) );
                }
            }
            if( fp3d_multiplayer::selected_method() == fp3d_multiplayer::method::lan ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "LAN Room", "局域网房间" ) );
                return;
            }
            if( fp3d_multiplayer::is_direct() ) {
                ImGui::Text( "%s: %s", lobby.host ? fp3d_ui::text( "TCP port", "TCP 端口" ) :
                             fp3d_ui::text( "Host address", "房主地址" ), lobby.code.c_str() );
                return;
            }
            if( !fp3d_eos::room_title().empty() ) {
                ImGui::TextWrapped( "%s  ·  %s", fp3d_eos::room_title().c_str(), fp3d_eos::room_locked() ?
                                    fp3d_ui::text( "Private", "私密" ) : fp3d_ui::text( "Public", "公开" ) );
            }
            ImGui::Text( "%s: %s", fp3d_ui::text( "Room code", "房间码" ), lobby.code.c_str() );
            if( ImGui::Button( fp3d_ui::text( "Copy code", "复制房间码" ) ) ) {
                ImGui::SetClipboardText( lobby.code.c_str() );
            }
        }

        void draw_members() {
            using namespace world_panel_style;
            const auto &members = fp3d_multiplayer::view().members;
            ImGui::TextColored( color( accent ), "%s  %u/%u", fp3d_ui::text( "Players", "玩家列表" ),
                                static_cast<unsigned>( members.size() ), fp3d_net::max_members );
            for( const auto &member : members ) {
                ImGui::TextWrapped( "%s%s%s  ·  %s", member.name.empty() ? fp3d_ui::text( "Syncing…", "同步中…" ) :
                                    member.name.c_str(),
                                    member.host ? fp3d_ui::text( " (Host)", "（房主）" ) : "",
                                    member.self ? fp3d_ui::text( " (You)", "（我）" ) : "",
                                    join_flow.lobby_status( member ) );
            }
        }

        void draw_tunnel_help() {
            using namespace world_panel_style;
            const char *title = fp3d_ui::text( "Tunnel setup", "内网穿透教程" );
            const auto &style = ImGui::GetStyle();
            const float width = ImGui::CalcTextSize( title ).x + 2.f * style.FramePadding.x;
            const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            if( ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right ) {
                ImGui::SameLine();
            }
            ImGui::BeginDisabled( fp3d_multiplayer::view().pending );
            if( ImGui::Button( title ) ) {
                tunnel_help_open = true;
                ImGui::OpenPopup( title );
            }
            ImGui::EndDisabled();
            if( !ImGui::IsPopupOpen( title ) ) {
                return;
            }
            const auto *viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos( viewport->GetCenter(), ImGuiCond_Appearing, ImVec2( .5f, .5f ) );
            ImGui::SetNextWindowSize( ImVec2( std::min( ImGui::GetFontSize() * 29.f,
                                              viewport->Size.x * .92f ), 0.f ) );
            ImGui::SetNextWindowSizeConstraints( ImVec2( 0.f, 0.f ),
                                                 ImVec2( viewport->Size.x * .92f, viewport->Size.y * .9f ) );
            if( ImGui::BeginPopupModal( title, &tunnel_help_open, ImGuiWindowFlags_NoResize |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize ) ) {
                ImGui::TextColored( color( accent ), "%s", fp3d_ui::text(
                                      "Host only: 1 tunnel works, 2 recommended", "房主建 1 条就能玩，推荐建 2 条" ) );
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                    "If the tunnel app runs on the host PC, use these local settings:",
                    "穿透软件和游戏在同一台电脑上，就照下面填。" ) );
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                    "1. TCP   127.0.0.1:27580   (required)", "第 1 条   TCP   127.0.0.1:27580   必开" ) );
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                    "2. UDP   127.0.0.1:27580   (optional)", "第 2 条   UDP   127.0.0.1:27580   可选" ) );
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                    "Match the local ports in the game. Skip UDP 27581. Send friends the public address and port for each tunnel.",
                    "游戏里的本地端口也填 27580，27581 不用开。\n"
                    "把每条隧道的公网地址和端口发给朋友。" ) );
                ImGui::Separator();
                ImGui::TextColored( color( accent ), "%s", fp3d_ui::text(
                                      "Joining? No tunnels needed", "朋友不用建隧道" ) );
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                    "Enter the host's public TCP address and TCP port. For a second tunnel, both players enable UDP. Enter its public UDP port and only fill in the UDP address if it differs.",
                    "照房主发的填服务器地址和 TCP 公网端口。\n"
                    "开了第 2 条，双方勾选 UDP，朋友填 UDP 公网端口。\n"
                    "两个地址一样，独立 UDP 地址就留空。" ) );
                if( ImGui::Button( fp3d_ui::text( "Got it [Esc]", "知道了 [Esc]" ), ImVec2( -1.f, 0.f ) ) ) {
                    tunnel_help_open = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }

        void draw_player_name( bool description ) {
            using namespace world_panel_style;
            const auto *label = fp3d_ui::text( "Player Name", "玩家名称" );
            const auto *save = fp3d_ui::text( "Save name", "保存名称" );
            const auto &style = ImGui::GetStyle();
            const float field = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize( label ).x -
                                ImGui::CalcTextSize( save ).x - 2.f * ( style.ItemSpacing.x + style.FramePadding.x );
            const bool compact = !description && field >= 6.f * ImGui::GetFontSize();
            if( compact ) {
                ImGui::AlignTextToFramePadding();
            }
            ImGui::TextColored( color( accent ), "%s", label );
            if( compact ) {
                ImGui::SameLine();
            }
            ImGui::PushStyleColor( ImGuiCol_FrameBg, color( description ? selected : inset ) );
            ImGui::PushStyleColor( ImGuiCol_Border, color( divider ) );
            ImGui::SetNextItemWidth( compact ? field : -1.f );
            ImGui::InputTextWithHint( "##multiplayer-name",
                                      fp3d_ui::text( "Enter your name", "填写玩家名称" ),
                                      player_name.data(), player_name.size() );
            ImGui::PopStyleColor( 2 );
            const auto name = fp3d_multiplayer::normalize_name( player_name.data() );
            if( compact ) {
                ImGui::SameLine();
            }
            ImGui::BeginDisabled( name.empty() || name == saved_name || fp3d_multiplayer::view().pending );
            if( ImGui::Button( save ) &&
                write_to_file( multiplayer_name_path(), [&]( std::ostream & stream ) {
                    stream << name << '\n';
                }, fp3d_ui::text( "Failed to save player name.", "无法保存玩家名称。" ) ) ) {
                saved_name = name;
                if( fp3d_eos::directory_requested() ) {
                    fp3d_eos::set_directory_name( saved_name );
                }
            }
            ImGui::EndDisabled();
            if( description && !name.empty() && name == saved_name ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Saved on this device.", "名称已保存在本机。" ) );
            }
        }

        static ImVec4 color( world_panel_style::rgb rgb ) {
            return { rgb.r / 255.f, rgb.g / 255.f, rgb.b / 255.f, 1.f };
        }
};

static void show_guest_system_menu( multiplayer_preview &panel, action_id requested = ACTION_NULL )
{
    auto &guest = panel.join_flow;
    const auto character = guest.admitted.id;
    if( character.empty() ) {
        return;
    }
    guest.suspend_local_input();
    panel.guest_modal = true;
    // Stop both the retained 3D HUD and the final SDL fallback from painting
    // the last world frame over the modal. draw_world republishes on return.
    fp3d_multiplayer::peer_view::presented = nullptr;
    fp3d_compositor::set_peer_session( true, true );
    const auto current = [&] {
        return guest.admitted.id == character && !guest.world_view.death_tick;
    };
    realtime::modal_input_state modal;
    modal.idle = [&] {
        fp3d_multiplayer::tick();
        guest.service();
        return current();
    };
    auto previous = realtime::exchange_modal_input( std::move( modal ) );
    const on_out_of_scope reset( [&] {
        realtime::exchange_modal_input( std::move( previous ) );
        panel.guest_modal = false;
        fp3d_compositor::set_peer_session( !guest.admitted.id.empty(), guest.world_view.death_tick ||
                                          guest.world_view.menu || guest.world_view.inventory );
        ui_manager::invalidate_all_ui_adaptors();
    } );
    const auto backdrop = std::make_shared<int>( 0 );
    fp3d_multiplayer::chat::block_input_while_open( backdrop );
    const auto action = requested == ACTION_NULL ? fp3d_multiplayer::guest_main_menu() : requested;
    if( !current() ) {
        return;
    }
    switch( action ) {
        case ACTION_KEYBINDINGS: {
            auto bindings = get_default_mode_input_context();
            fp3d_input::display_bindings( bindings );
            break;
        }
        case ACTION_OPTIONS:
            get_options().show( false );
            break;
        case ACTION_HELP:
            get_help().display_help();
            break;
        case ACTION_DEBUG: {
            // A peer has a presentation snapshot, not a local game to mutate.
            const auto &view = guest.world_view;
            popup( fp3d_ui::text( "Guest diagnostics\nPing: %d ms\nWorld tick: %s\nInput sequence: %s\nWorld editing is host-only.",
                                  "访客调试信息\n延迟：%d 毫秒\n世界帧：%s\n输入序号：%s\n修改世界的调试操作仅限房主使用。" ),
                   view.ping, std::to_string( view.tick ), std::to_string( view.sequence ) );
            break;
        }
        case ACTION_WORLD_MODS:
            if( world_generator && !guest.world_view.room_mods.empty() ) {
                // Processing the modal can disconnect the guest and reset the session.
                const auto mods = guest.world_view.room_mods;
                world_generator->show_active_world_mods( mods );
            }
            break;
        case ACTION_AUTOPICKUP:
        case ACTION_AUTONOTES:
        case ACTION_COLOR:
        case ACTION_ACTIONMENU:
            guest.open_guest_page( action );
            break;
        case ACTION_MAIN_MENU:
            if( query_yn( fp3d_ui::text( "Leave the multiplayer session?", "离开联机房间？" ) ) &&
                current() ) {
                fp3d_multiplayer::leave();
                guest = {};
                fp3d_multiplayer::chat::clear();
            }
            break;
        default:
            break;
    }
}

static std::optional<host_selection> show_multiplayer_preview(
    const std::optional<host_selection> &previous )
{
    multiplayer_preview panel( saved_multiplayer_name(), previous );
    fp3d_eos::directory_panel_scope directory_panel( true );
    const on_out_of_scope clear_chat( [] {
        if( !fp3d_multiplayer::view().host ) {
            fp3d_eos::forget_password();
        }
        fp3d_eos::set_activity( fp3d_eos::activity::online );
        fp3d_compositor::set_peer_session( false, false );
        fp3d_multiplayer::chat::clear();
        if( !is_main_menu_demo_active() ) {
            set_main_menu_demo_active( true );
        }
    } );
    input_context input( "SAVE_BROWSER", keyboard_mode::keychar );
    input.register_action( "QUIT" );
    input.register_action( "SELECT" );
    input.register_action( "MOUSE_MOVE" );
    input.register_action( "SCROLL_UP" );
    input.register_action( "SCROLL_DOWN" );
    input.register_action( "ANY_INPUT" );
    while( panel.get_is_open() && !panel.cancelled ) {
        fp3d_multiplayer::tick();
        const bool was_playing = !panel.join_flow.admitted.id.empty();
        panel.join_flow.service();
        const bool admitted = !panel.join_flow.admitted.id.empty();
        directory_panel.set_guest_admitted( admitted );
        fp3d_eos::set_activity( admitted ? fp3d_eos::activity::multiplayer : fp3d_eos::activity::online );
        if( !was_playing && !panel.join_flow.admitted.id.empty() ) {
            fp3d_compositor::apply_world_entry_preferences();
        }
        const auto &view = panel.join_flow.world_view;
        if( view.requested_program && view.game_job && view.requested_program == view.program ) {
            fp3d_compositor::set_peer_session( true, true );
            if( panel.join_flow.play_program() ) {
                ui_manager::invalidate_all_ui_adaptors();
            }
        }
        fp3d_compositor::set_peer_session( !panel.join_flow.admitted.id.empty(),
                                          view.death_tick || view.menu || view.inventory ||
                                          fp3d_multiplayer::chat::typing() );
        // A disconnect can also happen inside a nested guest dialog, before
        // the lobby loop samples was_playing.
        // A guest can have loaded the world but still be waiting for a
        // character or admission. Don't relaunch a second game in that gap.
        if( panel.join_flow.admitted.id.empty() && !panel.join_flow.waiting &&
            panel.join_flow.draft.empty() && !panel.join_flow.reconnecting() &&
            ( was_playing || !is_main_menu_demo_active() ) ) {
            set_main_menu_demo_active( true );
            ui_manager::invalidate_all_ui_adaptors();
        }
        {
            // Preserve a fast press/release between both lobby and guest frames.
            auto &trickle = ImGui::GetIO().ConfigInputTrickleEventQueue;
            restore_on_out_of_scope restore_trickle( trickle );
            trickle = true;
            ui_manager::redraw();
        }
        if( panel.create_world ) {
            panel.open_world_creator();
            continue;
        }
        if( panel.create_guest || !panel.resume_guest.empty() ) {
            const on_out_of_scope show_panel( [&] {
                panel.create_guest.reset();
                panel.resume_guest.clear();
            } );
            const std::string scratch = fp3d_identity::uuid();
            WORLD guest_world( "mp-" + scratch );
            using fp3d_multiplayer::join_check;
            std::string missing;
            const auto confirm = [] {
                return query_yn( fp3d_ui::text(
                                     "World rules, game data or mod contents differ from the host. Items or actions may be out of sync. Join anyway?",
                                     "检测到本机与房主的世界规则、游戏数据或模组内容存在差异，可能导致物品或操作不同步。是否继续加入？" ) );
            };
            const auto check = scratch.empty() ? join_check::invalid :
                               panel.join_flow.configure( guest_world, confirm, missing );
            switch( check ) {
                case join_check::ready:
                    break;
                case join_check::declined:
                    continue;
                case join_check::protocol:
                    popup( fp3d_ui::text( "Network protocols differ. Use the same game version as the host.",
                                          "检测到联机协议不一致，请使用与房主相同的游戏版本。" ) );
                    continue;
                case join_check::save_format:
                    popup( fp3d_ui::text( "Character save formats differ. Use the same game version as the host.",
                                          "检测到角色存档格式不一致，请使用与房主相同的游戏版本。" ) );
                    continue;
                case join_check::missing_mod:
                    popup( fp3d_ui::text( "Install the required mod before joining: %s",
                                          "检测到本机缺少房间所需模组 %s，请安装后再加入。" ), missing );
                    continue;
                case join_check::data:
                    popup( fp3d_ui::text( "Unable to read game data or mods on the host or this device.",
                                          "本机或房主无法完整读取游戏数据或模组文件。" ) );
                    continue;
                case join_check::invalid:
                    popup( fp3d_ui::text( "Could not prepare the world. Rejoin the lobby.",
                                          "无法载入房间配置，请重新进入大厅。" ) );
                    continue;
            }
            set_main_menu_demo_active( false );
            panel.join_flow.report_preparation( "loading" );
            const on_out_of_scope reset_status( [&] {
                panel.join_flow.report_preparation( "waiting" );
            } );
            fp3d_multiplayer::guest_creation( true );
            world_generator->set_active_world( &guest_world );
            const on_out_of_scope restore( [] {
                get_avatar() = avatar();
                MAPBUFFER.clear();
                overmap_buffer.clear();
                world_generator->set_active_world( nullptr );
                fp3d_multiplayer::guest_creation( false );
            } );
            try {
                std::string template_name;
                if( panel.create_guest == character_type::TEMPLATE ) {
                    const auto templates = character_templates();
                    if( templates.empty() ) {
                        popup( fp3d_ui::text(
                                   "No presets found. Save one in character creation or copy a .template file to:\n%s",
                                   "没有找到预设。在创建角色时保存预设，或将 .template 文件复制到：\n%s" ),
                               PATH_INFO::templatedir() );
                        continue;
                    }
                    panel.join_flow.report_preparation( "creating" );
                    const int selected = choose_character_template( templates,
                                         fp3d_ui::text( "Back", "返回" ) );
                    if( selected < 0 || static_cast<size_t>( selected ) >= templates.size() ||
                        fp3d_multiplayer::view().code.empty() ) {
                        continue;
                    }
                    template_name = templates[selected];
                    panel.join_flow.report_preparation( "loading" );
                }
                {
                    // This path never calls game::load(), which normally closes
                    // the mod loading overlay. Also close it on setup failure.
                    const on_out_of_scope close_loading( [] { loading_ui::done(); } );
                    g->setup();
                }
                // Resume also needs world data and an initialized local tileset, before
                // requesting the first map so no network frames queue during setup.
                if( fp3d_multiplayer::view().code.empty() ) {
                    continue;
                }
                if( !panel.resume_guest.empty() ) {
                    panel.join_flow.enter( panel.resume_guest );
                } else {
                    panel.join_flow.report_preparation( "creating" );
                    if( get_avatar().create( *panel.create_guest, template_name ) &&
                        !fp3d_multiplayer::view().code.empty() ) {
                        const auto styles = fp3d_multiplayer::choose_guest_starting_styles( get_avatar() );
                        if( !fp3d_multiplayer::view().code.empty() ) {
                            panel.join_flow.draft = fp3d_multiplayer::guest_choices( get_avatar(), styles );
                        }
                    }
                }
            } catch( const std::exception &err ) {
                popup( "%s", err.what() );
            }
            continue;
        }
        if( panel.launch ) {
            const WORLD *world = world_generator->get_world( panel.launch->world );
            if( world && fp3d_multiplayer::begin_loading( world->folder_path().get_unrelative_path() ) ) {
                return panel.launch;
            }
            panel.launch.reset();
            popup( fp3d_ui::text( "Cannot open the multiplayer world identity. Check the world folder.",
                                  "无法读取或创建联机世界标识，请检查世界目录。" ) );
        }
        if( panel.cancelled || !panel.get_is_open() ) {
            break;
        }
        const bool playing = !panel.join_flow.admitted.id.empty();
        const bool editing = ImGui::GetIO().WantTextInput ||
                             ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId );
        const auto action = playing ? wait_for_guest_input( input ) : input.handle_input( 33 );
        if( playing ) {
            auto &world = panel.join_flow.world_view;
            if( !world.death_tick && world.menu && world.inventory &&
                world.inventory->local_menu != ACTION_NULL ) {
                const auto requested = std::exchange( world.inventory->local_menu, ACTION_NULL );
                if( requested == ACTION_KEYBINDINGS || requested == ACTION_OPTIONS || requested == ACTION_HELP ||
                    requested == ACTION_WORLD_MODS || requested == ACTION_DEBUG ) {
                    world.menu.reset();
                    world.target.reset();
                    show_guest_system_menu( panel, requested );
                    continue;
                }
            }
            const auto &event = input.get_raw_input();
            if( event.type == input_event_t::keyboard_char || event.type == input_event_t::keyboard_code ) {
                const int key = event.get_first_input();
                const bool escape = key == KEY_ESCAPE || key == static_cast<int>( keycode::escape );
                const bool settings = key == KEY_F( 5 ) || key == static_cast<int>( keycode::f5 );
                if( escape && !editing && !fp3d_multiplayer::chat::typing() ) {
                    panel.back();
                    if( std::exchange( panel.guest_pause_requested, false ) ) {
                        show_guest_system_menu( panel );
                    }
                } else if( settings && !editing && !panel.join_flow.world_view.death_tick &&
                           !panel.join_flow.world_view.menu && !fp3d_multiplayer::chat::typing() ) {
                    show_guest_system_menu( panel, ACTION_KEYBINDINGS );
                } else if( !editing && !world.death_tick && !world.menu && !world.target &&
                           !fp3d_multiplayer::chat::typing() ) {
                    input_context shortcuts( "DEFAULTMODE", keyboard_mode::keycode );
                    shortcuts.register_action( action_ident( ACTION_DEBUG ) );
                    if( shortcuts.input_to_action( event ) == action_ident( ACTION_DEBUG ) ) {
                        show_guest_system_menu( panel, ACTION_DEBUG );
                    }
                }
            }
        } else if( fp3d_multiplayer::lobby_back_requested( action, input.get_raw_input() ) &&
                   panel.back() ) {
            break;
        }
    }
    fp3d_multiplayer::leave();
    return std::nullopt;
}

static const std::string title_github_label = "GitHub: cdda-modern-mode";
static std::chrono::steady_clock::time_point title_slide_start;

static std::optional<point> title_github_position( const catacurses::window &w, int sidebar )
{
    const int x = getmaxx( w ) - utf8_width( title_github_label ) - 2;
    const int y = getmaxy( w ) - 3;
    if( x <= sidebar || y < 1 ) {
        return std::nullopt;
    }
    return point( x, y );
}
#endif

static bool vertical_main_menu()
{
#if defined(TILES) && defined(ENABLE_FP3D)
    // Menu layout is shared by every view and control mode in Modern Mode builds.
    return true;
#else
    return false;
#endif
}

int main_menu::sidebar_width() const
{
    int width = 22;
    for( const std::string &item : vMenuItems ) {
        width = std::max( width, utf8_width( remove_color_tags( shortcut_text( c_white, item ) ) ) + 6 );
    }
    return width;
}

void main_menu::on_move() const
{
    sfx::play_variant_sound( "menu_move", "default", 100 );
}

void main_menu::on_error()
{
    sfx::play_variant_sound( "menu_error", "default", 100 );
}

//CJK characters have a width of 2, etc
static int utf8_width_notags( const char *s )
{
    int len = strlen( s );
    const char *ptr = s;
    int w = 0;
    bool inside_tag = false;
    while( len > 0 ) {
        uint32_t ch = UTF8_getch( &ptr, &len );
        if( ch == UNKNOWN_UNICODE ) {
            continue;
        }
        if( ch == '<' ) {
            inside_tag = true;
        } else if( ch == '>' ) {
            inside_tag = false;
            continue;
        }
        if( inside_tag ) {
            continue;
        }
        w += mk_wcwidth( ch );
    }
    return w;
}

std::vector<int> main_menu::print_menu_items( const catacurses::window &w_in,
        const std::vector<std::string> &vItems,
        size_t iSel, point offset, int spacing, bool main )
{
    const point win_offset( getbegx( w_in ), getbegy( w_in ) );
    std::vector<int> ret;
    std::string text;
    for( size_t i = 0; i < vItems.size(); ++i ) {
        if( i > 0 ) {
            text += std::string( spacing, ' ' );
        }
        ret.push_back( utf8_width_notags( text.c_str() ) );

        std::string temp = shortcut_text( iSel == i ? hilite( c_yellow ) : c_yellow, vItems[i] );
        text += string_format( "[%s]", colorize( temp, iSel == i ? hilite( c_white ) : c_white ) );
    }

    int text_width = utf8_width_notags( text.c_str() );
    if( text_width > getmaxx( w_in ) ) {
        offset.y -= std::ceil( text_width / getmaxx( w_in ) );
    }

    std::vector<std::string> menu_txt = foldstring( text, getmaxx( w_in ), ']' );

    int y_off = 0;
    int sel_opt = 0;
    for( const std::string &txt : menu_txt ) {
        trim_and_print( w_in, offset + point( 0, y_off ), getmaxx( w_in ), c_white, txt );
        if( !main ) {
            y_off++;
            continue;
        }
        std::vector<std::string> tmp_chars = utf8_display_split( remove_color_tags( txt ) );
        for( int x = 0; static_cast<size_t>( x ) < tmp_chars.size(); x++ ) {
            if( tmp_chars[x] == "[" ) {
                for( int x2 = x; static_cast<size_t>( x2 ) < tmp_chars.size(); x2++ ) {
                    if( tmp_chars[x2] == "]" ) {
                        inclusive_rectangle<point> rec( win_offset + offset + point( x, y_off ),
                                                        win_offset + offset + point( x2, y_off ) );
                        main_menu_button_map.emplace_back( rec, sel_opt++ );
                        break;
                    }
                }
            }
        }
        y_off++;
    }

    return ret;
}

void main_menu::display_sub_menu( int sel, const point &bottom_left, int sel_line )
{
    main_menu_sub_button_map.clear();
#if defined(TILES) && defined(ENABLE_FP3D)
    if( sel != getopt( main_menu_opts::MOTD ) && sel != getopt( main_menu_opts::CREDITS ) ) {
        return;
    }
#endif
    std::vector<std::string> sub_opts;
    int xlen = 0;
    main_menu_opts sel_o = static_cast<main_menu_opts>( sel );
    switch( sel_o ) {
        case main_menu_opts::CREDITS:
            display_text( mmenu_credits, _( "Credits" ), sel_line );
            return;
        case main_menu_opts::MOTD:
            //~ Message Of The Day
            display_text( mmenu_motd, _( "MOTD" ), sel_line );
            return;
        case main_menu_opts::SETTINGS:
            for( int i = 0; static_cast<size_t>( i ) < vSettingsSubItems.size(); ++i ) {
                nc_color clr = i == sel2 ? hilite( c_yellow ) : c_yellow;
                sub_opts.push_back( shortcut_text( clr, vSettingsSubItems[i] ) );
                int len = utf8_width( shortcut_text( clr, vSettingsSubItems[i] ), true );
                if( len > xlen ) {
                    xlen = len;
                }
            }
            break;
        case main_menu_opts::NEWCHAR:
            for( int i = 0; static_cast<size_t>( i ) < vNewGameSubItems.size(); i++ ) {
                nc_color clr = i == sel2 ? hilite( c_yellow ) : c_yellow;
                sub_opts.push_back( shortcut_text( clr, vNewGameSubItems[i] ) );
                int len = utf8_width( shortcut_text( clr, vNewGameSubItems[i] ), true );
                if( len > xlen ) {
                    xlen = len;
                }
            }
            break;
        case main_menu_opts::LOADCHAR:
        case main_menu_opts::WORLD: {
            const bool extra_opt = sel == getopt( main_menu_opts::WORLD );
            if( extra_opt ) {
                sub_opts.emplace_back( colorize( _( "Create World" ), sel2 == 0 ? hilite( c_yellow ) : c_yellow ) );
                xlen = utf8_width( sub_opts.back(), true );
            }
            int i = 0;
            for( const auto& [name, world] : world_generator->get_all_worlds() ) {
                int savegames_count = world->world_saves.size();
                nc_color clr = c_white;
                if( name == "TUTORIAL" || name == "DEFENSE" ) {
                    clr = c_light_cyan;
                }
                sub_opts.push_back( colorize( string_format( "%s (%d)", name, savegames_count ),
                                              ( sel2 == i + ( extra_opt ? 1 : 0 ) ) ? hilite( clr ) : clr ) );
                int len = utf8_width( sub_opts.back(), true );
                if( len > xlen ) {
                    xlen = len;
                }
                i++;
            }
        }
        break;
        case main_menu_opts::HELP:
        case main_menu_opts::QUIT:
        default:
            return;
    }

    if( sub_opts.empty() ) {
        return;
    }

    point top_left( bottom_left + point( 0, -( sub_opts.size() + 1 ) ) );
    if( vertical_main_menu() ) {
        xlen = std::min( xlen, TERMX - bottom_left.x - 4 );
        top_left = point( bottom_left.x, std::min( bottom_left.y,
                          std::max( 0, TERMY - 4 - static_cast<int>( sub_opts.size() ) ) ) );
    }

    // If sel2 somehow outgrew the options vector, clamp it back.
    sel2 = clamp( sel2, 0, static_cast<int>( sub_opts.size() ) - 1 );

    int height = sub_opts.size();
    if( vertical_main_menu() ) {
        height = std::min( height, TERMY - 4 - top_left.y );
        sub_opt_off = clamp( sub_opt_off, std::max( 0, sel2 - height + 1 ), sel2 );
        sub_opt_off = std::min( sub_opt_off, static_cast<int>( sub_opts.size() ) - height );
    } else if( top_left.y < 0 ) {
        // Options don't fit screen. Decrease height till they do.
        height += top_left.y;
        top_left.y = 0;

        // Calculate an offset from which to draw the options
        if( sel2 - 1 < sub_opt_off ) {
            // Trying to go below the showed options, decrease our offset
            sub_opt_off = sel2;
        } else if( sel2 + 1 > sub_opt_off + height ) {
            // We are going over the list the other way around - increase offset
            sub_opt_off = sel2 - height + 1;
        }
    } else {
        // Options fit the screen, no offset required.
        sub_opt_off = 0;
    }

    catacurses::window w_sub = catacurses::newwin( height + 2, xlen + 4, top_left );
    werase( w_sub );
    draw_border( w_sub, c_white );

    // Print as many options as decided previously, starting from the index sub_opt_offset
    for( int y = 0; y < height; y++ ) {
        int opt_index = sub_opt_off + y;
        bool is_selection = sel2 == opt_index;
        std::string opt = ( is_selection ? "» " : "  " ) + sub_opts[opt_index];
        int padding = ( xlen + 2 ) - utf8_width( opt, true );
        opt.append( std::max( 0, padding ), ' ' );
        nc_color clr = is_selection ? hilite( c_white ) : c_white;
        trim_and_print( w_sub, point( 1, y + 1 ), xlen + 2, clr, opt );
        inclusive_rectangle<point> rec( top_left + point( 1, y  + 1 ),
                                        top_left + point( xlen + 2, y + 1 ) );
        main_menu_sub_button_map.emplace_back( rec, std::pair<int, int> { sel, opt_index } );
    }
    if( static_cast<size_t>( height ) != sub_opts.size() ) {
        draw_scrollbar( w_sub, sel2, height, sub_opts.size(), point::south, c_white,
                        false );
    }
    wnoutrefresh( w_sub );
}

#if defined(TILES) && defined(ENABLE_FP3D)
static const std::array<std::string, 5> modern_title_top = {{
    R"ascii(  ____      _      _____      _       ____   _      __   __  ____    __  __     )ascii",
    R"ascii( / ___|    / \    |_   _|    / \     / ___| | |     \ \ / / / ___|  |  \/  |  _ )ascii",
    R"ascii(| |       / _ \     | |     / _ \   | |     | |      \ V /  \___ \  | |\/| | (_))ascii",
    R"ascii(| |___   / ___ \    | |    / ___ \  | |___  | |___    | |    ___) | | |  | |  _ )ascii",
    R"ascii( \____| /_/   \_\   |_|   /_/   \_\  \____| |_____|   |_|   |____/  |_|  |_| (_))ascii"
}};
static const std::array<std::string, 5> modern_title_bottom = {{
    R"ascii( __  __    ___    ____    _____   ____    _   _       __  __    ___    ____    _____ )ascii",
    R"ascii(|  \/  |  / _ \  |  _ \  | ____| |  _ \  | \ | |     |  \/  |  / _ \  |  _ \  | ____|)ascii",
    R"ascii(| |\/| | | | | | | | | | |  _|   | |_) | |  \| |     | |\/| | | | | | | | | | |  _|  )ascii",
    R"ascii(| |  | | | |_| | | |_| | | |___  |  _ <  | |\  |     | |  | | | |_| | | |_| | | |___ )ascii",
    R"ascii(|_|  |_|  \___/  |____/  |_____| |_| \_\ |_| \_|     |_|  |_|  \___/  |____/  |_____|)ascii"
}};

// Draw both rows on the same terminal grid. Keep the existing user palette and
// avoid changing shared SDL2 data or the live menu backdrop.
static void draw_modern_ascii_title( const catacurses::window &w, int content_left,
                                    int window_width, int window_height )
{
    const int available = std::max( 0, window_width - content_left - 1 );
    const int top_width = static_cast<int>( modern_title_top.front().size() );
    const int bottom_width = static_cast<int>( modern_title_bottom.front().size() );
    const int art_width = std::max( top_width, bottom_width );
    const bool art = get_option<bool>( "ENABLE_ASCII_TITLE" ) &&
                     available >= art_width && window_height >= 20;
    int y = std::max( 1, std::min( window_height / 8, window_height - ( art ? 17 : 9 ) ) );
    const auto draw_line = [&]( const std::string &line, const nc_color &color ) {
        const int x = content_left + std::max( 0, ( available - utf8_width( line ) ) / 2 );
        if( y < window_height - 4 && available > 0 ) {
            trim_and_print( w, point( x, y ), available - ( x - content_left ), color, line );
        }
        ++y;
    };
    if( art ) {
        for( const std::string &line : modern_title_top ) {
            draw_line( line, c_light_cyan );
        }
        ++y;
        for( const std::string &line : modern_title_bottom ) {
            draw_line( line, c_yellow );
        }
    } else {
        draw_line( "CATACLYSM:", c_light_cyan );
        draw_line( "MODERN MODE", c_yellow );
    }
    ++y;
    draw_line( "Based on CDDA 0.I-1 (Ito-1)", c_light_blue );
    draw_line( string_format( "Modern Mode | Build: %s", getVersionString() ), c_light_blue );
}
#endif


void main_menu::print_menu( const catacurses::window &w_open, int iSel, const point &offset,
                            int sel_line )
{
    main_menu_button_map.clear();

    // Define window size
    int window_width = getmaxx( w_open );
    int window_height = getmaxy( w_open );

    // Clear Lines
    werase( w_open );

    if( vertical_main_menu() ) {
        draw_border( w_open, c_white );
        const int sidebar = sidebar_width();
        if( sidebar > 1 && sidebar < window_width - 2 ) {
            wattron( w_open, c_white );
            mvwvline( w_open, point( sidebar, 1 ), LINE_XOXO, window_height - 2 );
            mvwaddch( w_open, point( sidebar, 0 ), LINE_OXXX );
            mvwaddch( w_open, point( sidebar, window_height - 1 ), LINE_XXOX );
            wattroff( w_open, c_white );
        }
    }

    // Draw horizontal line
    mvwhline( w_open, point( 1, window_height - 4 ), c_white, LINE_OXOX, window_width - 2 );

    if( !vertical_main_menu() && iSel == getopt( main_menu_opts::NEWCHAR ) ) {
        center_print( w_open, window_height - 2, c_yellow, vNewGameHints[sel2] );
    } else {
        center_print( w_open, window_height - 2, c_red,
                      _( "Bugs?  Suggestions?  Use links in MOTD to report them." ) );
    }

    center_print( w_open, window_height - 1, c_light_cyan, string_format( _( "Tip of the day: %s" ),
                  vdaytip ) );

    const bool vertical = vertical_main_menu();
#if defined(TILES) && defined(ENABLE_FP3D)
    draw_modern_ascii_title( w_open, sidebar_width() + 2, window_width, window_height );
#else
    int iLine = vertical ? std::min( window_height / 8,
                                    std::max( 0, window_height - static_cast<int>( mmenu_title.size() ) - 5 ) ) : 0;
    const int content_left = vertical ? sidebar_width() + 2 : 0;
    const int iOffsetX = content_left + std::max( 0,
                         ( window_width - content_left - FULL_SCREEN_WIDTH ) / 2 );

    if( get_option<bool>( "SEASONAL_TITLE" ) ) {
        switch( current_holiday ) {
            case holiday::new_year:
            case holiday::easter:
                break;
            case holiday::halloween:
                if( !vertical ) {
                    fold_and_print_from( w_open, point::zero, 30, 0, c_white, halloween_spider() );
                }
                fold_and_print_from( w_open, point( getmaxx( w_open ) - 25, offset.y - 8 ),
                                     25, 0, c_white, halloween_graves() );
                break;
            case holiday::thanksgiving:
            case holiday::christmas:
            case holiday::none:
            case holiday::num_holiday:
            default:
                break;
        }
    }

    if( mmenu_title.size() > 1 ) {
        for( const std::string &i_title : mmenu_title ) {
            nc_color cur_color = c_white;
            nc_color base_color = c_white;
            print_colored_text( w_open, point( iOffsetX, iLine++ ), cur_color, base_color, i_title );
        }
    } else {
        center_print( w_open, iLine++, c_light_cyan, mmenu_title[0] );
    }

    iLine++;
    center_print( w_open, iLine, c_light_blue,
                  fp3d_ui::text( "Version: 0.I-1 (Ito-1) Stable Release", "版本：0.I-1（Ito-1）稳定版" ) );

#endif

    if( vertical ) {
        const int width = sidebar_width();
#if defined(TILES) && defined(ENABLE_FP3D)
        const auto lobby = fp3d_multiplayer::eos_view().status;
        using fp3d_multiplayer::connection;
        const bool in_directory = !fp3d_eos::directory().players.empty();
        const char *lobby_status = in_directory ? fp3d_ui::text( "EOS Lobby connected", "已连接 EOS 大厅" ) :
                                   lobby == connection::connected ?
                                   fp3d_ui::text( "Lobby connected ✔", "已连接大厅 ✔" ) :
                                   lobby == connection::connecting ?
                                   fp3d_ui::text( "Connecting to lobby…", "正在连接大厅…" ) :
                                   lobby == connection::authenticated ?
                                   fp3d_ui::text( "Signed in; room not yet verified", "已登录 EOS，待验证房间连接" ) :
                                   fp3d_ui::text( "Multiplayer unavailable ×", "联机不可用 ×" );
        const int status_x = getmaxx( w_open ) - utf8_width( lobby_status ) - 2;
        if( status_x > width && ( lobby != connection::unavailable ||
                                  fp3d_multiplayer::eos_view().error != fp3d_multiplayer::issue::none ) ) {
            mvwprintz( w_open, point( status_x, 1 ), in_directory || lobby == connection::connected ? c_light_green :
                       lobby != connection::unavailable ? c_yellow : c_light_red, "%s", lobby_status );
        }
#endif
        const int world_button = getopt( main_menu_opts::WORLD );
        const int count = static_cast<int>( vMenuItems.size() ) - 1;
        const int available = std::max( 1, window_height - 5 );
        const int button_height = std::clamp( available / std::max( 1, count ), 1, 3 );
        const int gap = available >= count * button_height + count - 1 ? 1 : 0;
        const int step = button_height + gap;
        const int top = 1 + std::max( 0, ( available - count * step + gap ) / 2 );
        const int button_x = 2;
        const int button_width = width - 3;
        const point origin( getbegx( w_open ), getbegy( w_open ) );
#if defined(TILES) && defined(ENABLE_FP3D)
        std::vector<fp3d_menu::title_button> buttons;
        const auto slide_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now() - title_slide_start ).count();
#endif
        for( size_t i = 0; i < vMenuItems.size(); ++i ) {
            const int index = static_cast<int>( i );
            if( index == world_button ) {
                continue;
            }
            const int row = index - ( index > world_button ? 1 : 0 );
            const int y = top + row * step;
            if( y + button_height > window_height - 4 ) {
                break;
            }
            const bool selected = static_cast<int>( i ) == iSel;
            const std::string label = shortcut_text( c_yellow, vMenuItems[i] );
            trim_and_print( w_open, point( button_x + 2, y + button_height / 2 ),
                            button_width - 4, selected ? c_white : c_light_gray, label );
#if defined(TILES) && defined(ENABLE_FP3D)
            const int slide_remaining = fp3d_menu::title_slide_remaining( slide_ms, row );
            buttons.push_back( { button_x, y, button_width, button_height, selected,
                                 slide_remaining } );
            // Keyboard shortcuts remain immediate. Avoid clicking an invisible final slot.
            if( slide_remaining != 0 ) {
                continue;
            }
#endif
            main_menu_button_map.emplace_back( inclusive_rectangle<point>(
                                                   origin + point( button_x, y ),
                                                   origin + point( button_x + button_width - 1, y + button_height - 1 ) ), i );
        }
#if defined(TILES) && defined(ENABLE_FP3D)
        if( const auto link = title_github_position( w_open, width ) ) {
            mvwprintz( w_open, *link, c_light_cyan, "%s", title_github_label );
            fp3d_menu::set_title_link( origin.x + link->x, origin.y + link->y,
                                       utf8_width( title_github_label ) );
        } else {
            fp3d_menu::set_title_link( 0, 0, 0 );
        }
        fp3d_menu::set_title_buttons( w_open, std::move( buttons ), width );
#endif
        wnoutrefresh( w_open );
        const int selected_row = iSel - ( iSel > world_button ? 1 : 0 );
        display_sub_menu( iSel, origin + point( width + 2, top + selected_row * step ), sel_line );
        return;
    }

    int menu_length = 0;
    for( size_t i = 0; i < vMenuItems.size(); ++i ) {
        menu_length += utf8_width_notags( vMenuItems[i].c_str() ) + 2;
        if( !vMenuHotkeys[i].empty() ) {
            menu_length += utf8_width( vMenuHotkeys[i][0] );
        }
    }
    const int free_space = std::max( 0, window_width - menu_length - offset.x );
    const int spacing = free_space / ( static_cast<int>( vMenuItems.size() ) + 1 );
    const int width_of_spacing = spacing * ( vMenuItems.size() + 1 );
    const int adj_offset = std::max( 0, ( free_space - width_of_spacing ) / 2 );
    const int final_offset = offset.x + adj_offset + spacing;

    std::vector<int> offsets =
        print_menu_items( w_open, vMenuItems, iSel, point( final_offset, offset.y ), spacing, true );

    wnoutrefresh( w_open );

    const point p_offset( catacurses::getbegx( w_open ), catacurses::getbegy( w_open ) );

    display_sub_menu( iSel, p_offset + point( offsets[iSel], offset.y - 2 ), sel_line );
}

std::vector<std::string> main_menu::load_file( const std::string &path,
        const std::string &alt_text ) const
{
    std::vector<std::string> result;
    read_from_file_optional( path, [&result]( std::istream & fin ) {
        std::string line;
        while( std::getline( fin, line ) ) {
            if( !line.empty() && line[0] == '#' ) {
                continue;
            }
            result.push_back( line );
        }
    } );
    if( result.empty() ) {
        result.push_back( alt_text );
    }
    return result;
}

holiday main_menu::get_holiday_from_time()
{
    return ::get_holiday_from_time( 0, true );
}

void main_menu::init_windows()
{
    if( LAST_TERM == point( TERMX, TERMY ) && last_vertical_menu == vertical_main_menu() ) {
        return;
    }

    // main window should also expand to use available display space.
    // expanding to evenly use up half of extra space, for now.
    extra_w = ( ( TERMX - FULL_SCREEN_WIDTH ) / 2 ) - 1;
    int extra_h = ( ( TERMY - FULL_SCREEN_HEIGHT ) / 2 ) - 1;
    extra_w = ( extra_w > 0 ? extra_w : 0 );
    extra_h = ( extra_h > 0 ? extra_h : 0 );
    const int total_w = vertical_main_menu() ? TERMX : FULL_SCREEN_WIDTH + extra_w;
    const int total_h = vertical_main_menu() ? TERMY : FULL_SCREEN_HEIGHT + extra_h;

    // position of window within main display
    const point p0( ( TERMX - total_w ) / 2, ( TERMY - total_h ) / 2 );

    w_open = catacurses::newwin( total_h, total_w, p0 );

    menu_offset.y = total_h - 3;
    // note: if iMenuOffset is changed,
    // please update MOTD and credits to indicate how long they can be.

    LAST_TERM = point( TERMX, TERMY );
    last_vertical_menu = vertical_main_menu();
}

void main_menu::init_strings()
{
    // ASCII Art
    mmenu_title = load_file( PATH_INFO::title( current_holiday ), _( "Cataclysm: Dark Days Ahead" ) );
    // MOTD
    auto motd = load_file( PATH_INFO::motd(), _( "No message today." ) );

    mmenu_motd.clear();
    for( const std::string &line : motd ) {
        mmenu_motd += ( line.empty() ? " " : line ) + "\n";
    }
    mmenu_motd = colorize( mmenu_motd, c_light_red );
    mmenu_motd_len = foldstring( mmenu_motd, FULL_SCREEN_WIDTH - 2 ).size();

    // Credits
    mmenu_credits.clear();
    read_from_file_optional( PATH_INFO::credits(), [&]( std::istream & stream ) {
        std::string line;
        while( std::getline( stream, line ) ) {
            if( line[0] != '#' ) {
                mmenu_credits += ( line.empty() ? " " : line ) + "\n";
            }
        }
    } );

    if( mmenu_credits.empty() ) {
        mmenu_credits = _( "No credits information found." );
    }
    mmenu_credits_len = foldstring( mmenu_credits, FULL_SCREEN_WIDTH - 2 ).size();

    // fill menu with translated menu items
    vMenuItems.clear();
    vMenuItems.emplace_back( pgettext( "Main Menu", "<M|m>OTD" ) );
    vMenuItems.emplace_back( pgettext( "Main Menu", "<N|n>ew Game" ) );
#if defined(TILES) && defined(ENABLE_FP3D)
    vMenuItems.emplace_back( fp3d_ui::text( "Multiplaye<r|R>", "<R|r>多人模式" ) );
    vMenuItems.emplace_back( fp3d_ui::text( "<A|a> Load World", "<A|a>读取世界" ) );
#else
    vMenuItems.emplace_back( pgettext( "Main Menu", "Lo<a|A>d" ) );
#endif
    vMenuItems.emplace_back( pgettext( "Main Menu", "<W|w>orld" ) );
    vMenuItems.emplace_back( pgettext( "Main Menu", "T<u|U>torial Game" ) );
    vMenuItems.emplace_back( pgettext( "Main Menu", "Se<t|T>tings" ) );
#if defined(TILES) && defined(ENABLE_FP3D)
    vMenuItems.emplace_back( fp3d_ui::text( "Modern Settings", "现代设置" ) );
#endif
    vMenuItems.emplace_back( pgettext( "Main Menu", "H<e|E|?>lp" ) );
    vMenuItems.emplace_back( pgettext( "Main Menu", "<C|c>redits" ) );
#if !defined(EMSCRIPTEN)
    vMenuItems.emplace_back( pgettext( "Main Menu", "<Q|q>uit" ) );
#endif

    // new game menu items
    vNewGameSubItems.clear();
    vNewGameSubItems.emplace_back( pgettext( "Main Menu|New Game", "C<u|U>stom Character" ) );
    vNewGameSubItems.emplace_back( pgettext( "Main Menu|New Game", "<P|p>reset Character" ) );
    vNewGameSubItems.emplace_back( pgettext( "Main Menu|New Game", "<R|r>andom Character" ) );
    if( !MAP_SHARING::isSharing() ) { // "Play Now" function doesn't play well together with shared maps
        vNewGameSubItems.emplace_back( pgettext( "Main Menu|New Game",
                                       "Play Now!  (<D|d>efault Scenario)" ) );
        vNewGameSubItems.emplace_back( pgettext( "Main Menu|New Game", "Play N<o|O>w!" ) );
    }
    vNewGameHints.clear();
    vNewGameHints.emplace_back(
        _( "Allows you to fully customize points pool, scenario, and character's profession, stats, traits, skills and other parameters." ) );
    vNewGameHints.emplace_back( _( "Select from one of previously created character templates." ) );
    vNewGameHints.emplace_back(
        _( "Creates random character, but lets you preview the generated character and the scenario and change character and/or scenario if needed." ) );
    vNewGameHints.emplace_back(
        _( "Puts you right in the game, randomly choosing character's traits, profession, skills and other parameters.  Scenario is fixed to Evacuee." ) );
    vNewGameHints.emplace_back(
        _( "Puts you right in the game, randomly choosing scenario and character's traits, profession, skills and other parameters." ) );
    vNewGameHotkeys.clear();
    vNewGameHotkeys.reserve( vNewGameSubItems.size() );
    for( const std::string &item : vNewGameSubItems ) {
        vNewGameHotkeys.push_back( get_hotkeys( item ) );
    }

    // determine hotkeys from translated menu item text
    vMenuHotkeys.clear();
    for( const std::string &item : vMenuItems ) {
        vMenuHotkeys.push_back( get_hotkeys( item ) );
    }

    vWorldSubItems.clear();
    vWorldSubItems.emplace_back( pgettext( "Main Menu|World", "Sh<o|O>w World Mods" ) );
    vWorldSubItems.emplace_back( pgettext( "Main Menu|World", "Copy World Sett<i|I>ngs" ) );
    vWorldSubItems.emplace_back( pgettext( "Main Menu|World", "Character to Tem<p|P>late" ) );
    vWorldSubItems.emplace_back( pgettext( "Main Menu|World", "Toggle World <C|c>ompression" ) );
    vWorldSubItems.emplace_back( pgettext( "Main Menu|World", "<D|d>elete World" ) );
    vWorldSubItems.emplace_back( pgettext( "Main Menu|World", "<R|r>eset World" ) );

    vWorldHotkeys.clear();
    for( const std::string &item : vWorldSubItems ) {
        vWorldHotkeys.push_back( get_hotkeys( item ) );
    }

    vSettingsSubItems.clear();
    vSettingsSubItems.emplace_back( pgettext( "Main Menu|Settings", "<O|o>ptions" ) );
    vSettingsSubItems.emplace_back( pgettext( "Main Menu|Settings", "Ke<y|Y>bindings" ) );
    vSettingsSubItems.emplace_back( pgettext( "Main Menu|Settings", "A<u|U>topickup" ) );
    vSettingsSubItems.emplace_back( pgettext( "Main Menu|Settings", "Sa<f|F>emode" ) );
    vSettingsSubItems.emplace_back( pgettext( "Main Menu|Settings", "Colo<r|R>s" ) );
    vSettingsSubItems.emplace_back( pgettext( "Main Menu|Settings", "ImGui <S|s>tyles" ) );
    vSettingsSubItems.emplace_back( pgettext( "Main Menu|Settings", "<I|i>mGui Demo Screen" ) );

    vSettingsHotkeys.clear();
    for( const std::string &item : vSettingsSubItems ) {
        vSettingsHotkeys.push_back( get_hotkeys( item ) );
    }

    try {
        g->load_core_data();
    } catch( const std::exception &err ) {
        debugmsg( err.what() );
        std::exit( 1 );
    }
    vdaytip = SNIPPET.random_from_category( "tip" ).value_or( translation() ).translated();
}

void main_menu::display_text( const std::string &text, const std::string &title, int &selected )
{
    if( vertical_main_menu() ) {
        const point origin( getbegx( w_open ) + sidebar_width() + 2, getbegy( w_open ) + 1 );
        const int width = getmaxx( w_open ) - sidebar_width() - 3;
        const int height = getmaxy( w_open ) - 5;
        catacurses::window border = catacurses::newwin( height, width, origin );
        catacurses::window content = catacurses::newwin( height - 2, width - 2,
                                     origin + point( 1, 1 ) );
        draw_border( border, BORDER_COLOR, title );
        fold_and_print_from( content, point::zero, width - 2, selected, c_light_gray, text );
        draw_scrollbar( border, selected, height - 2, foldstring( text, width - 2 ).size(),
                        point::south, BORDER_COLOR, true );
        wnoutrefresh( border );
        wnoutrefresh( content );
        return;
    }
    const int w_open_height = getmaxy( w_open );
    const int b_height = FULL_SCREEN_HEIGHT - clamp( ( FULL_SCREEN_HEIGHT - w_open_height ) + 4, 0, 4 );
    const int vert_off = clamp( ( w_open_height - FULL_SCREEN_HEIGHT ) / 2, getbegy( w_open ), TERMY );

    catacurses::window w_border = catacurses::newwin( b_height, FULL_SCREEN_WIDTH,
                                  point( clamp( ( TERMX - FULL_SCREEN_WIDTH ) / 2, 0, TERMX ), vert_off ) );

    catacurses::window w_text = catacurses::newwin( b_height - 2, FULL_SCREEN_WIDTH - 2,
                                point( 1 + clamp( ( TERMX - FULL_SCREEN_WIDTH ) / 2, 0, TERMX ), 1 + vert_off ) );

    draw_border( w_border, BORDER_COLOR, title );

    int width = FULL_SCREEN_WIDTH - 2;
    int height = b_height - 2;
    const auto vFolded = foldstring( text, width );
    int iLines = vFolded.size();

    fold_and_print_from( w_text, point::zero, width, selected, c_light_gray, text );

    draw_scrollbar( w_border, selected, height, iLines, point::south, BORDER_COLOR, true );
    wnoutrefresh( w_border );
    wnoutrefresh( w_text );
}

void main_menu::load_char_templates()
{
    templates = character_templates();
}

bool main_menu::start_native_demo_game( game &session )
{
    return session.start_game();
}

bool main_menu::opening_screen()
{
#if defined(TILES) && defined(ENABLE_FP3D)
    const title_menu_outline::screen_scope use_outlined_title_controls;
    const on_out_of_scope stop_lobby( [] {
        if( fp3d_multiplayer::session_phase() != fp3d_multiplayer::phase::hosting ) {
            fp3d_multiplayer::stop();
        }
    } );
#endif
    // set holiday based on local system time
    current_holiday = get_holiday_from_time();

    if( music::get_music_id() != music::music_id::title ) {
        music::deactivate_music_id_all();
    } else {
        play_music( music::get_music_id_string() );
    }

    world_generator->set_active_world( nullptr );
#if defined(TILES) && defined(ENABLE_FP3D)
    fp3d_compositor::set_input_context( "MAIN_MENU" );
    // Only the real game reaches this entry. The backdrop worker exits in main().
    fp3d_eos::open_directory( saved_multiplayer_name() );
    // A queued world skips the title entirely. Do not spin up a second game
    // while preparing a direct load or a replacement character.
    const bool show_title = queued_world_to_load.empty() && queued_world_for_new_character.empty();
    if( show_title ) {
        start_native_menu_demo();
    }
    on_out_of_scope restore_menu_demo( []() {
        fp3d_menu::set_title_link_input( false );
        set_main_menu_demo_active( false );
    } );
#endif

    loading_ui::set_stage( _( "Reading the menu data" ) );
    world_generator->init();

    loading_ui::set_stage( _( "Loading the game data" ) );
    init_strings();

    loading_ui::set_stage( _( "Reading the character templates" ) );
    load_char_templates();

#if defined(TILES) && defined(ENABLE_FP3D)
    // The backdrop is optional: show the menu as soon as its own data is ready.
    // The regular presentation path polls for a validated live frame.
    loading_ui::end_startup();
    const fp3d_eos::directory_panel_scope directory_panel( true );
    set_main_menu_demo_active( show_title );
    bool first_menu_presentation = true;
#endif

    ctxt.register_cardinal();
    ctxt.register_action( "NEXT_TAB" );
    ctxt.register_action( "PREV_TAB" );
    ctxt.register_action( "PAGE_UP" );
    ctxt.register_action( "PAGE_DOWN" );
    ctxt.register_action( "CONFIRM" );
    ctxt.register_action( "QUIT" );

    // for mouse selection
    ctxt.register_action( "SELECT" );
    ctxt.register_action( "MOUSE_MOVE" );
    ctxt.register_action( "SCROLL_UP" );
    ctxt.register_action( "SCROLL_DOWN" );

    // for the menu shortcuts
    ctxt.register_action( "ANY_INPUT" );
    bool start = false;
    bool load_game = false;
#if defined(TILES) && defined(ENABLE_FP3D)
    std::string preferred_load_world;
#endif

    avatar &player_character = get_avatar();
    player_character = avatar();

    int sel_line = 0;

    // Make [Load Game] the default cursor position if there's game save available
    if( !world_generator->get_all_worlds().empty() ) {
        std::vector<std::string> worlds = world_generator->all_worldnames();
        last_world_pos = world_generator->get_world_index( world_generator->last_world_name );
        if( last_world_pos >= worlds.size() ) {
            last_world_pos = 0;
        }
        sel1 = getopt( main_menu_opts::LOADCHAR );
        sel2 = last_world_pos;
    }

    background_pane background;

    ui_adaptor ui;
    ui.on_redraw( [&]( const ui_adaptor & ) {
        init_windows();
        print_menu( w_open, sel1, menu_offset, sel_line );
    } );
    ui.on_screen_resize( [this]( ui_adaptor & ui ) {
        init_windows();
        ui.position_from_window( w_open );
    } );
    ui.mark_resize();

    if( !queued_world_for_new_character.empty() ) {
        // Only enter creation after the previous simulation and its map have been released.
        sel2 = 0;
        start = new_character_tab( queued_world_for_new_character );
        queued_world_for_new_character.clear();
    } else if( !queued_world_to_load.empty() ) {
        const auto selected = realtime::startup_character_id( *world_generator,
                              queued_world_to_load, queued_save_id_to_load );
        if( selected ) {
            start = main_menu::load_game( queued_world_to_load, save_t::from_save_id( *selected ) );
        } else {
            popup( fp3d_ui::text( "The requested world or character save is unavailable.",
                                  "找不到指定的世界或角色存档。" ) );
        }
        queued_world_to_load.clear();
        queued_save_id_to_load.clear();
        if( start ) {
            load_game = true;
        }
    }

#if defined(EMSCRIPTEN)
    EM_ASM( window.dispatchEvent( new Event( 'menuready' ) ); );
#endif

#if defined(TILES) && defined(ENABLE_FP3D)
    // Both title-screen entry points open the actual gameplay F5 dialog.
    const auto open_modern_settings = [&]() {
        if( !fp3d_compositor::requested() ) { return; }
        const std::string previous_tileset = get_option<std::string>( "TILES" );
        on_out_of_scope restore_title( [&]() {
            fp3d_compositor::set_input_context( "MAIN_MENU" );
            if( get_option<std::string>( "TILES" ) != previous_tileset ) {
                stop_native_menu_demo();
            }
            start_native_menu_demo();
            init_strings();
            init_windows();
            ui.mark_resize();
            ui_manager::invalidate_all_ui_adaptors();
        } );
        ui_manager::invalidate_all_ui_adaptors();
        input_context gameplay = get_default_mode_input_context();
        fp3d_input::display_bindings( gameplay );
    };
#endif
    while( !start ) {
#if defined(TILES) && defined(ENABLE_FP3D)
        fp3d_multiplayer::tick();
        if( first_menu_presentation ) {
            title_slide_start = std::chrono::steady_clock::now();
        }
        // A cancelled character or failed load can return to this same
        // menu instance. Only restart the producer once it is visible again.
        if( !is_main_menu_demo_active() ) {
            set_main_menu_demo_active( true );
        }
        fp3d_menu::set_title_link_input( true );
        ui.invalidate_ui();
#endif
        ui_manager::redraw();
#if defined(TILES) && defined(ENABLE_FP3D)
        if( first_menu_presentation ) {
            fp3d_menu::timeline_mark( "menu_shown" );
            first_menu_presentation = false;
        }
        // Keep receiving live frames while the menu remains interactive.
        const int last_button = std::max( 0, static_cast<int>( vMenuItems.size() ) - 2 );
        const auto slide_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now() - title_slide_start ).count();
        const bool sliding = fp3d_menu::title_slide_remaining( slide_ms, last_button ) != 0;
        const bool return_to_lobby = fp3d_multiplayer::take_lobby_return();
        if( return_to_lobby ) {
            sel1 = getopt( main_menu_opts::MULTIPLAYER );
        }
        const bool live_background = is_main_menu_demo_active() && get_option<bool>( fp3d_menu::background_option );
        std::string action = return_to_lobby ? "CONFIRM" : sliding ? ctxt.handle_input( 16 ) :
                             ( live_background || fp3d_multiplayer::view().status != fp3d_multiplayer::connection::unavailable ) ?
                             ctxt.handle_input( 33 ) : ctxt.handle_input();
        fp3d_menu::set_title_link_input( false );
#else
        std::string action = ctxt.handle_input();
#endif
        input_event sInput = ctxt.get_raw_input();
#if defined(TILES) && defined(ENABLE_FP3D)
        if( return_to_lobby ) {
            sInput = input_event();
        }
        if( fp3d_compositor::requested() && fp3d_input::is_mode_settings_key( sInput ) ) {
            open_modern_settings();
            continue;
        }
#endif

        // check automatic menu shortcuts
        bool match = false;
        for( int i = 0; static_cast<size_t>( i ) < vMenuHotkeys.size() && !match; ++i ) {
            for( const std::string &hotkey : vMenuHotkeys[i] ) {
                if( sInput.text == hotkey && ( vertical_main_menu() || sel1 != i ) ) {
                    sel1 = vertical_main_menu() && i == getopt( main_menu_opts::WORLD ) ?
                           getopt( main_menu_opts::LOADCHAR ) : i;
                    sel2 = sel1 == getopt( main_menu_opts::LOADCHAR ) ? last_world_pos : 0;
                    sel_line = 0;
                    if( vertical_main_menu() ) {
                        if( i != getopt( main_menu_opts::MOTD ) && i != getopt( main_menu_opts::CREDITS ) ) {
                            action = "CONFIRM";
                        }
                    } else if( i == getopt( main_menu_opts::HELP ) ) {
                        action = "CONFIRM";
                    } else if( i == getopt( main_menu_opts::QUIT ) ) {
                        action = "QUIT";
                    }
                    match = true;
                    break;
                }
            }
        }
        if( !vertical_main_menu() && sel1 == getopt( main_menu_opts::SETTINGS ) ) {
            for( int i = 0; !match && static_cast<size_t>( i ) < vSettingsSubItems.size(); ++i ) {
                for( const std::string &hotkey : vSettingsHotkeys[i] ) {
                    if( sInput.text == hotkey ) {
                        sel2 = i;
                        action = "CONFIRM";
                        match = true;
                        break;
                    }
                }
            }
        }
        if( !vertical_main_menu() && sel1 == getopt( main_menu_opts::NEWCHAR ) ) {
            for( int i = 0; !match && static_cast<size_t>( i ) < vNewGameSubItems.size(); ++i ) {
                for( const std::string &hotkey : vNewGameHotkeys[i] ) {
                    if( sInput.text == hotkey ) {
                        sel2 = i;
                        action = "CONFIRM";
                        match = true;
                        break;
                    }
                }
            }
        }

#if defined(TILES) && defined(ENABLE_FP3D)
        if( action == "SELECT" ) {
            const auto coord = ctxt.get_coordinates_text( catacurses::stdscr );
            // Direct button activation, even if mouse motion already selected it.
            const auto hit = std::find_if( main_menu_button_map.begin(), main_menu_button_map.end(),
            [&]( const auto &button ) {
                return button.second == getopt( main_menu_opts::MODERN_SETTINGS ) &&
                       coord && button.first.contains( *coord );
            } );
            if( hit != main_menu_button_map.end() ) {
                sel1 = getopt( main_menu_opts::MODERN_SETTINGS );
                sel2 = sel_line = 0;
                on_move();
                open_modern_settings();
                continue;
            }
        }
        if( action == "CONFIRM" && sel1 == getopt( main_menu_opts::MODERN_SETTINGS ) ) {
            open_modern_settings();
            continue;
        }
#endif

        // handle mouse click
        if( action == "SELECT" || action == "MOUSE_MOVE" ) {
            std::optional<point> coord = ctxt.get_coordinates_text( catacurses::stdscr );
            for( const auto &it : main_menu_button_map ) {
                if( coord.has_value() && it.first.contains( coord.value() ) ) {
                    if( sel1 != it.second ) {
                        sel1 = it.second;
                        sel2 = sel1 == getopt( main_menu_opts::LOADCHAR ) ? last_world_pos : 0;
                        sel_line = 0;
                        on_move();
                    }
                    if( action == "SELECT" &&
                        ( vertical_main_menu() || sel1 == getopt( main_menu_opts::HELP ) || sel1 == getopt( main_menu_opts::QUIT ) ||
                          ( vertical_main_menu() && sel1 == getopt( main_menu_opts::LOADCHAR ) ) ||
                          ( vertical_main_menu() && sel1 == getopt( main_menu_opts::TUTORIAL ) ) ) ) {
                        action = "CONFIRM";
                    }
                    ui_manager::redraw();
                    match = true;
                    break;
                }
            }
            if( !match ) {
                for( const auto &it : main_menu_sub_button_map ) {
                    if( coord.has_value() && it.first.contains( coord.value() ) ) {
                        if( sel1 != it.second.first || sel2 != it.second.second ) {
                            on_move();
                        }
                        sel1 = it.second.first;
                        sel2 = it.second.second;
                        sel_line = 0;
                        if( action == "SELECT" ) {
                            action = "CONFIRM";
                        }
                        ui_manager::redraw();
                        break;
                    }
                }
            }
        }

        // also check special keys
        if( action == "QUIT" ) {
#if !defined(EMSCRIPTEN)
            if( query_yn( _( "Really quit?" ) ) ) {
                return false;
            }
#endif
        } else if( action == "LEFT" || action == "PREV_TAB" || action == "RIGHT" || action == "NEXT_TAB" ) {
            sel_line = 0;
            const bool next = action == "RIGHT" || action == "NEXT_TAB";
            const int count = getopt( main_menu_opts::NUM_MENU_OPTS );
            sel1 = inc_clamp_wrap( sel1, next, count );
            if( vertical_main_menu() && sel1 == getopt( main_menu_opts::WORLD ) ) {
                sel1 = inc_clamp_wrap( sel1, next, count );
            }
            sel2 = sel1 == getopt( main_menu_opts::LOADCHAR ) ? last_world_pos : 0;
            on_move();
        } else if( action == "UP" || action == "DOWN" ||
                   action == "PAGE_UP" || action == "PAGE_DOWN" ||
                   action == "SCROLL_UP" || action == "SCROLL_DOWN" ) {
            if( vertical_main_menu() && ( action == "UP" || action == "DOWN" ) ) {
                const int count = getopt( main_menu_opts::NUM_MENU_OPTS );
                sel1 = inc_clamp_wrap( sel1, action == "DOWN", count );
                if( sel1 == getopt( main_menu_opts::WORLD ) ) {
                    sel1 = inc_clamp_wrap( sel1, action == "DOWN", count );
                }
                sel2 = sel1 == getopt( main_menu_opts::LOADCHAR ) ? last_world_pos : 0;
                sel_line = 0;
                on_move();
                continue;
            }
            if( vertical_main_menu() && sel1 != getopt( main_menu_opts::MOTD ) &&
                sel1 != getopt( main_menu_opts::CREDITS ) ) {
                continue;
            }
            int max_item_count = 0;
            int min_item_val = 0;
            main_menu_opts opt = static_cast<main_menu_opts>( sel1 );
            switch( opt ) {
                case main_menu_opts::MOTD:
                case main_menu_opts::CREDITS:
                    if( action == "UP" || action == "PAGE_UP" || action == "SCROLL_UP" ) {
                        if( sel_line > 0 ) {
                            sel_line--;
                        }
                    } else if( action == "DOWN" || action == "PAGE_DOWN" || action == "SCROLL_DOWN" ) {
                        int effective_height = sel_line + FULL_SCREEN_HEIGHT - 2;
                        if( vertical_main_menu() ) {
                            effective_height = sel_line + getmaxy( w_open ) - 7;
                        }
                        const int text_lines = vertical_main_menu() ? foldstring(
                                                   opt == main_menu_opts::CREDITS ? mmenu_credits : mmenu_motd,
                                                   getmaxx( w_open ) - sidebar_width() - 5 ).size() :
                                               ( opt == main_menu_opts::CREDITS ? mmenu_credits_len : mmenu_motd_len );
                        if( effective_height < text_lines ) {
                            sel_line++;
                        }
                    }
                    break;
                case main_menu_opts::LOADCHAR:
                    max_item_count = world_generator->get_all_worlds().size();
                    break;
                case main_menu_opts::WORLD:
                    // extra 1 = "Create New World"
                    max_item_count = world_generator->get_all_worlds().size() + 1;
                    break;
                case main_menu_opts::NEWCHAR:
                    max_item_count = vNewGameSubItems.size();
                    break;
                case main_menu_opts::SETTINGS:
                    max_item_count = vSettingsSubItems.size();
                    break;
                case main_menu_opts::TUTORIAL:
                case main_menu_opts::HELP:
                case main_menu_opts::QUIT:
                default:
                    break;
            }
            if( max_item_count > 0 ) {
                if( action == "UP" || action == "PAGE_UP" || action == "SCROLL_UP" ) {
                    sel2--;
                    if( sel2 < min_item_val ) {
                        sel2 = max_item_count - 1;
                    }
                } else if( action == "DOWN" || action == "PAGE_DOWN" || action == "SCROLL_DOWN" ) {
                    sel2++;
                    if( sel2 >= max_item_count ) {
                        sel2 = min_item_val;
                    }
                }
                on_move();
            }
        } else if( action == "CONFIRM" ) {
            const main_menu_opts selected_page = static_cast<main_menu_opts>( sel1 );
            const bool modal_page = vertical_main_menu() &&
                                    ( selected_page == main_menu_opts::NEWCHAR ||
                                      selected_page == main_menu_opts::WORLD ||
                                      selected_page == main_menu_opts::SETTINGS );
            do {
            if( modal_page ) {
                uilist menu;
                menu.title = remove_color_tags( shortcut_text( c_white, vMenuItems[sel1] ) );
                const int create_world_entry = static_cast<int>( vNewGameSubItems.size() );
                if( selected_page == main_menu_opts::WORLD ) {
                    menu.entries.emplace_back( 0, true, MENU_AUTOASSIGN, _( "Create World" ) );
                    int index = 1;
                    for( const std::string &name : world_generator->all_worldnames() ) {
                        menu.entries.emplace_back( index++, true, MENU_AUTOASSIGN,
                                                   string_format( "%s (%zu)", name,
                                                           world_generator->get_world( name )->world_saves.size() ) );
                    }
                } else {
                    const auto &items = selected_page == main_menu_opts::NEWCHAR ?
                                        vNewGameSubItems : vSettingsSubItems;
                    if( selected_page == main_menu_opts::NEWCHAR ) {
                        menu.entries.emplace_back( create_world_entry, true, 'w',
                                                   fp3d_ui::text( "Create World", "新建世界" ) );
                    }
                    for( size_t i = 0; i < items.size(); ++i ) {
                        menu.entries.emplace_back( static_cast<int>( i ), true, MENU_AUTOASSIGN,
                                                   remove_color_tags( shortcut_text( c_white, items[i] ) ) );
                    }
                }
                const int back = static_cast<int>( menu.entries.size() );
                menu.entries.emplace_back( back, true, 'q', _( "<- Back to Main Menu" ), c_yellow, c_yellow );
                menu.query();
                if( menu.ret < 0 || menu.ret >= back ) {
                    break;
                }
                if( selected_page == main_menu_opts::NEWCHAR && menu.ret == create_world_entry ) {
#if defined(TILES) && defined(ENABLE_FP3D)
                    if( WORLD *world = world_generator->make_new_world() ) {
                        preferred_load_world = world->world_name;
                    }
#endif
                    continue;
                }
                sel2 = menu.ret;
            }
            switch( selected_page ) {
#if defined(TILES) && defined(ENABLE_FP3D)
                case main_menu_opts::MULTIPLAYER: {
                    // Hosts leave opening_screen on success. Guests keep the
                    // lobby loop until the first playable world view is ready.
                    g->gamemode = nullptr;
                    fp3d_lan::set_identity_directory( PATH_INFO::config_dir_path().get_unrelative_path() );
                    fp3d_multiplayer::start();
                    std::optional<host_selection> previous;
                    while( auto choice = show_multiplayer_preview( previous ) ) {
                        const int old_selection = sel2;
                        sel2 = 0;
                        start = choice->character ? main_menu::load_game( choice->world, *choice->character ) :
                                new_character_tab( choice->world );
                        load_game = start && choice->character.has_value();
                        sel2 = old_selection;
                        fp3d_multiplayer::finish_loading( start );
                        if( start ) {
                            break;
                        }
                        previous = std::move( choice );
                    }
                    break;
                }
#endif
                case main_menu_opts::HELP:
                    get_help().display_help();
                    break;
                case main_menu_opts::QUIT:
                    if( !vertical_main_menu() || query_yn( _( "Really quit?" ) ) ) {
                        return false;
                    }
                    break;
                case main_menu_opts::TUTORIAL:
                    if( vertical_main_menu() && !query_yn( fp3d_ui::text( "Start tutorial game?", "开始教程游戏？" ) ) ) {
                        break;
                    }
                    if( MAP_SHARING::isSharing() ) {
                        on_error();
                        popup( _( "Tutorial doesn't work with shared maps." ) );
                    } else {
                        on_out_of_scope cleanup( [&player_character]() {
                            g->gamemode.reset();
                            player_character = avatar();
                            world_generator->set_active_world( nullptr );
                        } );
                        g->gamemode = get_special_game( special_game_type::TUTORIAL );
                        // check world
                        WORLD *world = world_generator->make_new_world( special_game_type::TUTORIAL );
                        if( world == nullptr ) {
                            break;
                        }
                        world->active_mod_order.clear();
                        world->active_mod_order.emplace_back( MOD_INFORMATION_dda );
                        world->active_mod_order.emplace_back( MOD_INFORMATION_dda_tutorial );
                        world_generator->set_active_world( world );
                        try {
                            g->setup();
                        } catch( const std::exception &err ) {
                            debugmsg( "Error: %s", err.what() );
                            break;
                        }
                        if( !g->gamemode->init() ) {
                            break;
                        }
                        cleanup.cancel();
                        start = true;
                        if( g->gametype() == special_game_type::TUTORIAL ) {
                            load_game = true;
                        }
                    }
                    break;
#if defined(TILES) && defined(ENABLE_FP3D)
                case main_menu_opts::MODERN_SETTINGS:
                    // Handled before the generic native sub-screen dispatcher.
                    break;
#endif
                case main_menu_opts::SETTINGS:
                    if( sel2 == 0 ) {        /// Options
#if defined(TILES) && defined(ENABLE_FP3D)
                        const std::string previous_tileset = get_option<std::string>( "TILES" );
                        const bool previous_background = get_option<bool>( fp3d_menu::background_option );
#endif
                        get_options().show( false );
#if defined(TILES) && defined(ENABLE_FP3D)
                        if( get_option<std::string>( "TILES" ) != previous_tileset ||
                            get_option<bool>( fp3d_menu::background_option ) != previous_background ) {
                            stop_native_menu_demo();
                            start_native_menu_demo();
                        }
#endif
                        // The language may have changed- gracefully handle this.
                        init_strings();
                    } else if( sel2 == 1 ) { /// Keybindings
                        input_context ctxt_default = get_default_mode_input_context();
                        ctxt_default.display_menu();
                    } else if( sel2 == 2 ) { /// Autopickup
                        get_auto_pickup().show();
                    } else if( sel2 == 3 ) { /// Safemode
                        get_safemode().show();
                    } else if( sel2 == 4 ) { /// Colors
                        all_colors.show_gui();
                    } else if( sel2 == 5 ) {
                        style_picker picker;
                        picker.show();
                    } else if( sel2 == 6 ) { /// ImGui demo
                        imgui_demo_ui demo;
                        demo.run();
                    }
                    break;
                case main_menu_opts::WORLD:
                    sel2 = std::min<int>( sel2, world_generator->get_all_worlds().size() );
                    world_tab( sel2 > 0 ? world_generator->get_world_name( sel2 - 1 ) : "" );
                    break;
                case main_menu_opts::LOADCHAR:
#if defined(TILES) && defined(ENABLE_FP3D)
                    {
                        using fp3d_save_preview::world_action;
                        std::string preferred_world = std::move( preferred_load_world );
                        preferred_load_world.clear();
                        while( auto chosen = fp3d_save_preview::browse_worlds( preferred_world ) ) {
                            if( !chosen->world.empty() ) {
                                preferred_world = chosen->world;
                            }
                            switch( chosen->action ) {
                                case world_action::load:
                                    start = chosen->save &&
                                            main_menu::load_game( chosen->world, *chosen->save );
                                    load_game = start;
                                    break;
                                case world_action::manage_world:
                                    world_tab( chosen->world );
                                    if( !world_generator->has_world( preferred_world ) ) {
                                        preferred_world.clear();
                                    }
                                    break;
                                case world_action::create_character:
                                case world_action::load_template:
                                case world_action::random_character: {
                                    restore_on_out_of_scope restore_selection( sel2 );
                                    sel2 = chosen->action == world_action::load_template ? 1 :
                                           chosen->action == world_action::random_character ? 2 : 0;
                                    start = new_character_tab( chosen->world );
                                    break;
                                }
                            }
                            if( start ) {
                                break;
                            }
                            if( !is_main_menu_demo_active() ) {
                                set_main_menu_demo_active( true );
                            }
                        }
                    }
#else
                    if( static_cast<std::size_t>( sel2 ) < world_generator->get_all_worlds().size() ) {
                        start = load_character_tab( world_generator->get_world_name( sel2 ) );
                        if( start ) {
                            load_game = true;
                        }
                    } else {
                        popup( _( "No world to load." ) );
                    }
#endif
                    break;
                case main_menu_opts::NEWCHAR:
                    start = new_character_tab();
                    break;
                case main_menu_opts::MOTD:
                case main_menu_opts::CREDITS:
                default:
                    break;
            }
            } while( modal_page && !start );
        }
    }
    if( start && !load_game && get_scenario() ) {
        add_msg( get_scenario()->description( player_character.male ) );

        if( get_option<std::string>( "ETERNAL_WEATHER" ) != "normal" ) {
            if( player_character.posz() >= 0 ) {
                add_msg( _( "You feel as if this %1$s will last forever…" ),
                         get_options().get_option( "ETERNAL_WEATHER" ).getValueName() );
            }
        }
    }
    return true;
}

static bool can_enter_world( const WORLD *world )
{
    if( !world ) {
        return false;
    }
    if( world->simulation_settings().mode == world_simulation_mode::modern_realtime &&
        !modern_realtime_preview_available() ) {
        popup( _( "This build cannot play modern realtime worlds yet." ) );
        return false;
    }
    return true;
}

bool main_menu::new_character_tab( const std::string &worldname )
{
    avatar &pc = get_avatar();
    // Preset character templates
    if( sel2 == 1 ) {
        if( templates.empty() ) {
            on_error();
            popup( _( "No templates found!" ) );
            return false;
        }
        while( true ) {
            const int opt_val = choose_character_template( templates,
                                worldname.empty() ? _( "<- Back to Main Menu" ) :
                                fp3d_ui::text( "Back", "返回" ) );
            if( opt_val < 0 || static_cast<size_t>( opt_val ) >= templates.size() ) {
                return false;
            }

            std::string res = query_popup()
                              .context( "LOAD_DELETE_CANCEL" ).default_color( c_white )
                              .message( _( "What to do with template \"%s\"?" ), templates[opt_val] )
                              .option( "LOAD" ).option( "DELETE" ).option( "CANCEL" ).cursor( 0 )
                              .query().action;
            if( res == "DELETE" &&
                query_yn( _( "Are you sure you want to delete %s?" ), templates[opt_val] ) ) {
                const auto path = PATH_INFO::templatedir() + templates[opt_val] + ".template";
                if( !remove_file( path ) ) {
                    popup( _( "Sorry, something went wrong." ) );
                } else {
                    templates.erase( templates.begin() + opt_val );
                }
            } else if( res == "LOAD" ) {
                on_out_of_scope cleanup( [&pc]() {
                    pc = avatar();
                    world_generator->set_active_world( nullptr );
                } );
                g->gamemode = nullptr;
                WORLD *world = worldname.empty() ? world_generator->pick_world() :
                               world_generator->get_world( worldname );
                if( !can_enter_world( world ) ) {
                    continue;
                }
                if( !world->world_saves.empty() ) {
                    if( !query_yn(
                            _( "Many game features will not work correctly with multiple characters in the same world.  Create a new character anyway?" ) ) ) {
                        return false;
                    }
                }

                world_generator->set_active_world( world );
                try {
                    g->setup();
                } catch( const std::exception &err ) {
                    debugmsg( "Error: %s", err.what() );
                    continue;
                }
                if( !pc.create( character_type::TEMPLATE, templates[opt_val] ) ) {
                    load_char_templates();
                    MAPBUFFER.clear();
                    overmap_buffer.clear();
                    return false;
                }
                if( !g->start_game() ) {
                    return false;
                }
                cleanup.cancel();
                return true;
            }

            if( templates.empty() ) {
                return false;
            }
        }
    } else { ///Non-template options
        on_out_of_scope cleanup( [&pc]() {
            pc = avatar();
            world_generator->set_active_world( nullptr );
        } );
        g->gamemode = nullptr;
        // First load the mods, this is done by
        // loading the world.
        // Pick a world, suppressing prompts if it's "play now" mode.
        const bool is_play_now = sel2 == 3 || sel2 == 4;
        WORLD *world = worldname.empty() ? world_generator->pick_world( !is_play_now, is_play_now ) :
                       world_generator->get_world( worldname );
        if( !can_enter_world( world ) ) {
            return false;
        }
        // The solo death picker already offered a separate save in this world.
        // Keep the normal warning for creation from the title screen.
        const bool from_death = !queued_world_for_new_character.empty() &&
                                queued_world_for_new_character == world->world_name &&
                                world->simulation_settings().mode == world_simulation_mode::modern_realtime;
        if( !from_death && !world->world_saves.empty() ) {
            if( !query_yn(
                    _( "Many game features will not work correctly with multiple characters in the same world.  Create a new character anyway?" ) ) ) {
                return false;
            }
        }
        world_generator->set_active_world( world );
        try {
            g->setup();
        } catch( const std::exception &err ) {
            debugmsg( "Error: %s", err.what() );
            return false;
        }
        character_type play_type = character_type::CUSTOM;
        switch( sel2 ) {
            case 0:
                play_type = character_type::CUSTOM;
                break;
            case 2:
                play_type = character_type::RANDOM;
                break;
            case 3:
                play_type = character_type::NOW;
                break;
            case 4:
                play_type = character_type::FULL_RANDOM;
                break;
        }
        if( !pc.create( play_type ) ) {
            load_char_templates();
            MAPBUFFER.clear();
            overmap_buffer.clear();
            return false;
        }

        if( !g->start_game() ) {
            return false;
        }
        cleanup.cancel();
        return true;
    }
    return false;
}

bool main_menu::load_game( std::string const &worldname, save_t const &savegame )
{
    avatar &pc = get_avatar();
    on_out_of_scope cleanup( [&pc]() {
        pc = avatar();
        world_generator->set_active_world( nullptr );
    } );

    g->gamemode = nullptr;
    WORLD *world = world_generator->get_world( worldname );
    if( !can_enter_world( world ) ) {
        return false;
    }
    const auto remember_selection = [&] {
        world_generator->last_world_name = world->world_name;
        world_generator->last_character_name = savegame.decoded_name();
        world_generator->save_last_world_info();
    };
    const bool live = world->simulation_settings().mode == world_simulation_mode::modern_realtime;
    if( !live ) {
        remember_selection();
    }
    world_generator->set_active_world( world );

    try {
        g->setup();
    } catch( const std::exception &err ) {
        debugmsg( "Error: %s", err.what() );
        return false;
    }

    if( g->load( savegame ) ) {
        if( live ) {
            remember_selection();
        }
        cleanup.cancel();
        return true;
    }

    return false;
}

#if !defined(TILES) || !defined(ENABLE_FP3D)
static std::optional<std::chrono::seconds> get_playtime_from_save( const WORLD *world,
        const save_t &save )
{
    cata_path playtime_file = world->folder_path() / ( save.base_path() + ".pt" );
    std::optional<std::chrono::seconds> pt_seconds;
    if( file_exist( playtime_file ) ) {
        read_from_file( playtime_file, [&pt_seconds]( std::istream & fin ) {
            if( fin.eof() ) {
                return;
            }
            std::chrono::seconds::rep dur_seconds = 0;
            fin.imbue( std::locale::classic() );
            fin >> dur_seconds;
            pt_seconds = std::chrono::seconds( dur_seconds );
        } );
    }
    return pt_seconds;
}
#endif

bool main_menu::load_character_tab( const std::string &worldname )
{
#if defined(TILES) && defined(ENABLE_FP3D)
    if( auto chosen = fp3d_save_preview::browse( worldname ) ) {
        return main_menu::load_game( chosen->first, chosen->second );
    }
    return false;
#else
    WORLD *cur_world = world_generator->get_world( worldname );
    savegames = cur_world->world_saves;
    if( MAP_SHARING::isSharing() ) {
        auto new_end = std::remove_if( savegames.begin(), savegames.end(), []( const save_t &str ) {
            return str.decoded_name() != MAP_SHARING::getUsername();
        } );
        savegames.erase( new_end, savegames.end() );
    }

    if( savegames.empty() ) {
        on_error();
        //~ %s = world name
        popup( _( "%s has no characters to load!" ), worldname );
        return false;
    }

    uilist mmenu;
    mmenu.title = string_format( _( "Load character from \"%s\"" ), worldname );
    mmenu.border_color = c_white;
    int opt_val = 0;
    for( const save_t &s : savegames ) {
        std::optional<std::chrono::seconds> playtime = get_playtime_from_save( cur_world, s );
        std::string save_str = s.decoded_name();
        std::string playtime_str;
        if( playtime ) {
            std::chrono::seconds::rep tmp_sec = playtime->count();
            int pt_sec = static_cast<int>( tmp_sec % 60 );
            int pt_min = static_cast<int>( tmp_sec % 3600 ) / 60;
            int pt_hrs = static_cast<int>( tmp_sec / 3600 );
            playtime_str = string_format( "<color_c_light_blue>[%02d:%02d:%02d]</color>",
                                          pt_hrs, pt_min, static_cast<int>( pt_sec ) );
        }
        // TODO: Replace this API to allow adding context without an empty description.
        mmenu.entries.emplace_back( opt_val++, true, MENU_AUTOASSIGN, save_str, "", playtime_str );
    }
    mmenu.entries.emplace_back( opt_val, true, 'q', _( "<- Back to Main Menu" ), c_yellow, c_yellow );
    mmenu.query();
    opt_val = mmenu.ret;
    if( opt_val < 0 || static_cast<size_t>( opt_val ) >= savegames.size() ) {
        return false;
    }

    return main_menu::load_game( worldname, savegames[opt_val] );
#endif
}

#if defined(TILES) && defined(ENABLE_FP3D)
static void edit_realtime_world( WORLD &world )
{
    using namespace fp3d_realtime_settings;
    class settings_window : public cataimgui::window
    {
        public:
            explicit settings_window( const world_simulation_settings &initial ) :
                cataimgui::window( fp3d_ui::text( "Realtime settings", "现代实时设置" ),
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize ),
                draft( initial ) {}
            world_simulation_settings draft;
            result choice = result::editing;
            cataimgui::bounds get_bounds() override {
                const ImVec2 size = ImGui::GetMainViewport()->Size;
                const float line = ImGui::GetFrameHeightWithSpacing();
                return { -1.f, -1.f, std::min( size.x * .92f, line * 22.f ),
                         std::min( size.y * .9f, line * 13.f ) };
            }
            void draw_controls() override {
                if( choice == result::editing ) {
                    choice = fp3d_realtime_settings::draw( draft );
                }
            }
    } panel( world.simulation_settings() );
    input_context input( "SAVE_BROWSER", keyboard_mode::keychar );
    input.register_action( "QUIT" );
    input.register_action( "COORDINATE" );
    input.register_action( "ANY_INPUT" );
    input.register_action( "MOUSE_MOVE" );
    input.register_action( "SELECT" );
    auto &trickle = ImGui::GetIO().ConfigInputTrickleEventQueue;
    restore_on_out_of_scope restore_trickle( trickle );
    trickle = true;
    while( panel.get_is_open() ) {
        ui_manager::redraw();
        if( !panel.get_is_open() || panel.choice == result::cancel ) {
            return;
        }
        if( panel.choice == result::save ) {
            if( world.update_realtime_settings( panel.draft ) ) {
                return;
            }
            panel.choice = result::editing;
            popup( fp3d_ui::text( "Could not save world settings.", "无法保存世界设置。" ) );
        }
        if( input.handle_input( 33 ) == "QUIT" && !ImGui::GetIO().WantTextInput ) {
            return;
        }
    }
}
#endif

void main_menu::world_tab( const std::string &worldname )
{
    // The legacy world tab passes an empty name for its Create World row.
    if( worldname.empty() ) {
        WORLD *world = world_generator->make_new_world();
        // NOLINTNEXTLINE(cata-use-localized-sorting)
        if( world != nullptr && last_world_pos < world_generator->all_worldnames().size() &&
            world->world_name < world_generator->all_worldnames()[last_world_pos] ) {
            last_world_pos++;
        }
        return;
    }

    if( !world_generator->has_world( worldname ) ) {
        return;
    }
    uilist mmenu( string_format( _( "Manage world \"%s\"" ), worldname ), {} );
    mmenu.border_color = c_white;
    int opt_val = 0;
    std::array<char, 6> hotkeys = { 'm', 's', 't', 'c', 'd', 'r' };
    for( const std::string &it : vWorldSubItems ) {
        mmenu.entries.emplace_back( opt_val, true, hotkeys[opt_val],
                                    remove_color_tags( shortcut_text( c_white, it ) ) );
        ++opt_val;
    }
    WORLD *const managed = world_generator->get_world( worldname );
    const int edit_realtime = opt_val++;
    if( managed->simulation_settings().mode == world_simulation_mode::modern_realtime ) {
        mmenu.entries.emplace_back( edit_realtime, true, 'e',
                                    fp3d_ui::text( "Realtime settings", "调整现代实时设置" ) );
    }
    mmenu.entries.emplace_back( opt_val, true, 'q',
                                vertical_main_menu() ? _( "Back" ) : _( "<- Back to Main Menu" ),
                                c_yellow, c_yellow );
    mmenu.query();
    opt_val = mmenu.ret;
    if( opt_val == edit_realtime ) {
#if defined(TILES) && defined(ENABLE_FP3D)
        edit_realtime_world( *managed );
        return;
#else
        auto settings = managed->simulation_settings();
        int selected = 0;
        while( true ) {
            uilist options( fp3d_ui::text( "Realtime settings", "现代实时设置" ), {} );
            options.selected = selected;
            options.addentry( 0, true, 'i', string_format( fp3d_ui::text(
                              "Interaction speed  %d×", "互动时间缩减倍率  %d×" ), settings.interaction_rate ) );
            options.addentry( 1, true, 't', string_format( fp3d_ui::text(
                              "Real minutes per game day  %d", "游戏一天对应的现实分钟数  %d" ), settings.day_minutes ) );
            options.addentry( 2, true, 'k', string_format( fp3d_ui::text(
                              "Keep inventory on death  %s", "死亡不掉落  %s" ),
                              settings.keep_inventory_on_death ? _( "On" ) : _( "Off" ) ) );
            options.addentry( 3, true, 's', fp3d_ui::text( "Save", "保存设置" ) );
            options.addentry( 4, true, 'q', _( "Cancel" ) );
            options.query();
            selected = options.ret;
            if( selected == 0 || selected == 1 ) {
                int &value = selected == 0 ? settings.interaction_rate : settings.day_minutes;
                const int maximum = selected == 0 ? world_simulation_settings::max_interaction_rate :
                                    world_simulation_settings::max_day_minutes;
                int input = value;
                if( query_int( input, true, selected == 0 ?
                               fp3d_ui::text( "Interaction speed (1–%d). Jobs use a fixed 50-minute day, then divide by this speed. Jobs originally under 2s are instant, others take at least 2s. Health and drug effects use only the multiplier.",
                                              "互动时间缩减倍率（1–%d）。工作按固定 50 分钟一天换算，再除以倍率。原耗时不足 2 秒即时完成，其余至少用现实 2 秒。疾病、中毒、药效、戒断、缓痛、恢复及长时状态只应用倍率。" ) :
                               fp3d_ui::text( "Real minutes per game day (1–%d)", "游戏一天对应的现实分钟数（1–%d）" ), maximum ) ) {
                    if( input >= 1 && input <= maximum ) {
                        value = input;
                    } else {
                        popup( fp3d_ui::text( "Enter a number from 1 to %d.", "请输入1到%d之间的数字。" ), maximum );
                    }
                }
            } else if( selected == 2 ) {
                settings.keep_inventory_on_death = !settings.keep_inventory_on_death;
            } else if( selected == 3 && !managed->update_realtime_settings( settings ) ) {
                popup( fp3d_ui::text( "Could not save world settings.", "无法保存世界设置。" ) );
            } else {
                return;
            }
        }
#endif
    }
    if( opt_val < 0 || static_cast<size_t>( opt_val ) >= vWorldSubItems.size() ) {
        return;
    }

    auto clear_world = [this, &worldname]( bool do_delete ) {
        world_generator->delete_world( worldname, do_delete );
        last_world_pos = world_generator->get_world_index( world_generator->last_world_name );
        savegames.clear();
        MAPBUFFER.clear();
        overmap_buffer.clear();
        if( do_delete ) {
            sel2 = 0; // reset to create world selection
        }
    };

    switch( opt_val ) {
        case 0: // Active World Mods
            world_generator->show_active_world_mods(
                world_generator->get_world( worldname )->active_mod_order );
            break;
        case 1: // Copy World settings
            world_generator->make_new_world( true, worldname );
            break;
        case 2: // Character to Template
            if( load_character_tab( worldname ) ) {
                avatar &pc = get_avatar();
                pc.setID( character_id(), true );
                pc.reset_all_missions();
                pc.character_to_template( pc.name );
                pc = avatar();
                world_generator->set_active_world( nullptr );
                MAPBUFFER.clear();
                overmap_buffer.clear();
                load_char_templates();
            }
            break;
        case 3: // Toggle save compression
            if( world_generator->get_world( worldname )->has_compression_enabled() ) {
                if( query_yn( _( "Disable save compression?" ) ) ) {
                    world_generator->get_world( worldname )->set_compression_enabled( false );
                }
            } else {
                if( query_yn( _( "Enable save compression?" ) ) ) {
                    world_generator->get_world( worldname )->set_compression_enabled( true );
                }
            }
            break;
        case 4: // Delete World
            if( query_yn( fp3d_ui::text(
                              "Delete world \"%s\" and all its character saves?",
                              "删除世界「%s」及其中的所有角色存档？" ), worldname ) ) {
                clear_world( true );
            }
            break;
        case 5: // Reset World
            if( query_yn( fp3d_ui::text(
                              "Reset world \"%s\"? All character saves and map progress will be removed.",
                              "重置世界「%s」？所有角色存档和地图进度都会清除。" ), worldname ) ) {
                clear_world( false );
            }
            break;
        default:
            break;
    }
}

std::string main_menu::halloween_spider()
{
    static const std::string spider =
        "\\ \\ \\/ / / / / / / /\n"
        " \\ \\/\\/ / / / / / /\n"
        "\\ \\/__\\/ / / / / /\n"
        " \\/____\\/ / / / /\n"
        "\\/______\\/ / / /\n"
        "/________\\/ / /\n"
        "__________\\/ /\n"
        "___________\\/\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "        |\n"
        "  , .   |  . ,\n" // NOLINT(cata-text-style)
        "  { | ,--, | }\n" // NOLINT(cata-text-style)
        "   \\\\{~~~~}//\n"
        "  /_/ {<color_c_red>..</color>} \\_\\\n"
        "  { {      } }\n"
        "  , ,      , ."; // NOLINT(cata-text-style)

    return spider;
}

std::string main_menu::halloween_graves()
{
    static const std::string graves =
        "                    _\n"
        "        -q       __(\")_\n"
        "         (\\      \\_  _/\n"
        " .-.   .-''\"'.     |/\n" // NOLINT(cata-text-style)
        "|RIP|  | RIP |   .-.\n"
        "|   |  |     |  |RIP|\n"
        ";   ;  |     | ,'---',"; // NOLINT(cata-text-style)

    return graves;
}
