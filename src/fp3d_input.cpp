#include "fp3d_ui_language.h"
#include "fp3d_input.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <future>
#include <optional>
#include <cstdint>
#include <system_error>
#include <utility>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include "fp3d_ai_api.h"
#include "fp3d_multiplayer.h"
#include "fp3d_npc_dialogue.h"
#endif
#include "fp3d_camera.h"
#include "fp3d_compositor.h"
#include "fp3d_modern_ui.h"
#include "fp3d_peer_view.h"
#include "worldfactory.h"
#include "fp3d_hud.h"
#include "fp3d_hud_layout.h"
#include "fp3d_hud_transparency.h"
#include "fp3d_iris_pack.h"
#include "fp3d_menu_demo.h"
#include "fp3d_performance.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_simple_ui.h"
#include "fp3d_pickup_preferences.h"
#include "fp3d_survival_transparency.h"
#include "fp3d_vrm_animation.h"
#include "fp3d_vrm_cache.h"
#include "fp3d_player_model_loader.h"
#include "cata_scope_helpers.h"
#include "avatar.h"
#include "game.h"
#include "map.h"
#include "vehicle.h"
#include "creature_tracker.h"
#include "realtime_vehicle.h"
#include "veh_type.h"
#include "input_context.h"
#include "input.h"
#include "translations.h"
#include "translation_manager.h"
#include "cata_imgui.h"
#include "imgui/imgui.h"
#if defined(_WIN32)
#include "imgui/imgui_stdlib.h"
#endif
#include "ui_manager.h"
#include "options.h"
#include "realtime_session.h"
#include "sdl_wrappers.h"
#include "sdltiles.h"

// This is the same conversion the SDL backend uses when queuing an ImGui key.
ImGuiKey ImGui_ImplSDL3_KeyEventToImGuiKey( SDL_Keycode keycode, SDL_Scancode scancode );

namespace fp3d_input
{
namespace
{
bool editing_modifiers = false;

#if defined(_WIN32)
std::shared_future<fp3d_ai_api::test_result> api_connection_test;

bool api_test_running()
{
    return api_connection_test.valid() && api_connection_test.wait_for( std::chrono::seconds( 0 ) ) !=
           std::future_status::ready;
}

const char *api_test_message( fp3d_ai_api::test_result outcome )
{
    using fp3d_ai_api::test_status;
    switch( outcome.status ) {
        case test_status::success:
            return fp3d_ui::text( "Connection succeeded. The model responded.", "连接成功，模型已响应。" );
        case test_status::missing_fields:
            return fp3d_ui::text( "Enter the API key, URL and model name.", "请填写 API 密钥、调用网址和模型名称。" );
        case test_status::invalid_key:
            return fp3d_ui::text( "Check the API key for spaces or invalid characters.", "请检查 API 密钥中的空格或无效字符。" );
        case test_status::invalid_url:
            return fp3d_ui::text( "Enter a valid HTTPS API URL without a query or fragment.",
                                  "请输入有效的 HTTPS 调用网址，网址中请省略查询参数和片段。" );
        case test_status::https_required:
            return fp3d_ui::text( "Use HTTPS for remote services. HTTP is available for localhost.",
                                  "远程服务需使用 HTTPS。本机服务可使用 HTTP。" );
        case test_status::timed_out:
            return fp3d_ui::text( "The connection test timed out.", "连接测试超时。" );
        case test_status::network_error:
            return fp3d_ui::text( "Could not reach the API. Check the URL and network connection.",
                                  "无法连接 API，请检查调用网址和网络连接。" );
        case test_status::invalid_response:
            return fp3d_ui::text( "The API did not return a Chat Completions response.",
                                  "服务返回的内容不符合 Chat Completions 格式。" );
        case test_status::disabled_in_menu_demo:
            return fp3d_ui::text( "API requests are disabled in the title-screen demo.",
                                  "主界面演示已停用 API 请求。" );
        case test_status::http_error:
            switch( outcome.http_status ) {
                case 401:
                case 403:
                    return fp3d_ui::text( "Authentication failed. Check the key and its permissions.",
                                          "鉴权失败，请检查 API 密钥及其权限。" );
                case 404:
                    return fp3d_ui::text( "Endpoint or model not found. Check the URL and model name.",
                                          "找不到接口或模型，请检查调用网址和模型名称。" );
                case 429:
                    return fp3d_ui::text( "Rate limit or quota reached.", "已达到服务限流或额度上限。" );
                default:
                    return fp3d_ui::text( "The API rejected the test request.", "服务拒绝了测试请求。" );
            }
    }
    return "";
}

const char *request_source( fp3d_ai_api::request_kind kind )
{
    switch( kind ) {
        case fp3d_ai_api::request_kind::connection_test:
            return fp3d_ui::text( "Connection test", "连接测试" );
        case fp3d_ai_api::request_kind::player_dialogue:
            return fp3d_ui::text( "Player dialogue", "玩家对话" );
        case fp3d_ai_api::request_kind::npc_chatter:
            return fp3d_ui::text( "NPC chatter", "NPC 闲聊" );
    }
    return "";
}

std::string request_status( const fp3d_ai_api::request_log_entry &entry )
{
    using fp3d_ai_api::test_status;
    if( !entry.status ) {
        return fp3d_ui::text( "Waiting", "等待中" );
    }
    switch( *entry.status ) {
        case test_status::success:
            return fp3d_ui::text( "Success", "成功" );
        case test_status::timed_out:
            return fp3d_ui::text( "Timed out", "超时" );
        case test_status::network_error:
            return fp3d_ui::text( "Network error", "网络错误" );
        case test_status::http_error:
            return "HTTP " + std::to_string( entry.http_status );
        case test_status::invalid_response:
            return fp3d_ui::text( "Invalid response", "响应无效" );
        case test_status::disabled_in_menu_demo:
            return fp3d_ui::text( "Disabled in demo", "演示中停用" );
        case test_status::missing_fields:
        case test_status::invalid_key:
        case test_status::invalid_url:
        case test_status::https_required:
            return fp3d_ui::text( "Settings error", "设置错误" );
    }
    return "";
}

std::string token_text( std::optional<std::uint64_t> count )
{
    return count ? std::to_string( *count ) : "—";
}

void draw_api_request_log()
{
    if( !ImGui::CollapsingHeader( fp3d_ui::text( "Request Log and Usage", "请求日志与用量" ) ) ) {
        return;
    }
    const fp3d_ai_api::request_log log = fp3d_ai_api::request_log_snapshot();
    if( log.requests == 0 ) {
        ImGui::TextDisabled( "%s", fp3d_ui::text( "No API requests this session.", "本次运行还没有 API 请求。" ) );
        return;
    }
    const auto completed = log.succeeded + log.failed;
    ImGui::TextWrapped( fp3d_ui::text(
                            "This session  %llu requests · %llu waiting · %llu succeeded · %llu failed",
                            "本次运行  %llu 次请求 · %llu 等待中 · %llu 成功 · %llu 失败" ),
                        static_cast<unsigned long long>( log.requests ),
                        static_cast<unsigned long long>( log.requests - completed ),
                        static_cast<unsigned long long>( log.succeeded ),
                        static_cast<unsigned long long>( log.failed ) );
    ImGui::TextWrapped( fp3d_ui::text( "HTTP attempts  %llu", "HTTP 尝试  %llu 次" ),
                        static_cast<unsigned long long>( log.http_attempts ) );
    if( completed > 0 ) {
        ImGui::TextWrapped( fp3d_ui::text( "Completed  %.2f s average · %.2f s longest",
                                         "已完成请求  平均 %.2f 秒 · 最长 %.2f 秒" ),
                            log.completed_wait_ms / ( 1000.0 * completed ), log.longest_wait_ms / 1000.0 );
    }
    ImGui::TextWrapped( fp3d_ui::text( "Tokens  %s in · %s out · %s total (%llu replies with usage)",
                                     "Token 用量  输入 %s · 输出 %s · 合计 %s（%llu 条响应含用量）" ),
                        token_text( log.tokens.input ).c_str(), token_text( log.tokens.output ).c_str(),
                        token_text( log.tokens.total ).c_str(), static_cast<unsigned long long>( log.tokens.reports ) );
    ImGui::TextDisabled( "%s", fp3d_ui::text( "Latest 100 requests · — means no usage reported",
                         "最近 100 次请求 · — 表示服务商未返回用量" ) );
    if( ImGui::BeginTable( "##api_request_log", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp,
                          ImVec2( 0, ImGui::GetTextLineHeightWithSpacing() * 10 ) ) ) {
        ImGui::TableSetupScrollFreeze( 0, 1 );
        ImGui::TableSetupColumn( "#" );
        ImGui::TableSetupColumn( fp3d_ui::text( "Source", "来源" ) );
        ImGui::TableSetupColumn( fp3d_ui::text( "Status", "状态" ) );
        ImGui::TableSetupColumn( fp3d_ui::text( "Wait (s)", "等待（秒）" ) );
        ImGui::TableSetupColumn( fp3d_ui::text( "Input", "输入" ) );
        ImGui::TableSetupColumn( fp3d_ui::text( "Output", "输出" ) );
        ImGui::TableSetupColumn( fp3d_ui::text( "Total", "合计" ) );
        ImGui::TableHeadersRow();
        for( const fp3d_ai_api::request_log_entry &entry : log.entries ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text( "%llu", static_cast<unsigned long long>( entry.number ) );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( request_source( entry.kind ) );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( request_status( entry ).c_str() );
            ImGui::TableNextColumn();
            ImGui::Text( "%.2f", entry.wait_ms / 1000.0 );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( token_text( entry.tokens.input ).c_str() );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( token_text( entry.tokens.output ).c_str() );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( token_text( entry.tokens.total ).c_str() );
        }
        ImGui::EndTable();
    }
}
#endif

enum class player_model_source : unsigned { tiles, vrm, mmd };

player_model_source model_source( const std::string &file )
{
    if( file.empty() ) {
        return player_model_source::tiles;
    }
    constexpr std::string_view extension = ".pmx";
    const auto suffix = std::string_view( file ).substr( file.size() - std::min( file.size(), extension.size() ) );
    const bool pmx = std::equal( suffix.begin(), suffix.end(), extension.begin(), extension.end(),
    []( unsigned char a, char b ) { return std::tolower( a ) == b; } );
    return pmx ? player_model_source::mmd : player_model_source::vrm;
}

struct player_model_scan {
    fp3d_player_model::model_catalog::index entries;
    std::string error;
};

// The scan may finish after the settings window closes. Keep its worker
// separate from the dialog so closing the dialog never joins it.
struct player_model_list {
    player_model_scan result;
    std::future<player_model_scan> worker;
    bool scanned = false;

    void refresh() {
        if( worker.valid() ) {
            return;
        }
        const auto root = fp3d_player_model::game_model_directory();
        const auto cache = fp3d_vrm::enabled_game_cache_directory();
        try {
            worker = std::async( std::launch::async, [root, cache] {
                fp3d_player_model::model_catalog catalog( root, cache );
                const bool ok = catalog.ensure_directory() && catalog.refresh();
                return player_model_scan{ catalog.entries(), ok ? "" : catalog.error() };
            } );
        } catch( const std::exception &error ) {
            result.error = error.what();
            scanned = true;
        }
    }

    void poll() {
        if( worker.valid() && worker.wait_for( std::chrono::seconds( 0 ) ) ==
            std::future_status::ready ) {
            try {
                result = worker.get();
            } catch( const std::exception &error ) {
                result.error = error.what();
            }
            scanned = true;
        }
    }
};

enum class player_cache_action { inspect, trim, clear, rebuild };

struct player_cache_panel {
    fp3d_vrm::cache_usage usage;
    std::future<fp3d_vrm::cache_usage> worker;
    std::chrono::steady_clock::time_point inspected{};
    player_cache_action action = player_cache_action::inspect;
    bool trim_requested = false;
    std::string status;

    void start( player_cache_action next ) {
        if( worker.valid() ) {
            trim_requested |= next == player_cache_action::trim;
            return;
        }
        const auto root = fp3d_vrm::game_cache_directory();
        const auto limit = fp3d_vrm::game_cache_limit();
        using fp3d_vrm::cache_operation;
        const auto operation = next == player_cache_action::clear ? cache_operation::clear :
                               next == player_cache_action::trim ? cache_operation::trim : cache_operation::inspect;
        try {
            worker = std::async( std::launch::async, [root, operation, limit] {
                return fp3d_vrm::manage_disk_cache( root, operation, limit );
            } );
            action = next;
            inspected = std::chrono::steady_clock::now();
        } catch( const std::exception & ) {
            status = fp3d_ui::text( "Could not start cache management.", "无法启动缓存管理。" );
        }
    }

    void poll() {
        if( !worker.valid() || worker.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready ) {
            return;
        }
        try {
            usage = worker.get();
            if( action == player_cache_action::rebuild ) {
                fp3d_compositor::reload_player_model( true );
                status = fp3d_ui::text( "Requested verification and repair of the selected model cache.", "已请求校验并补建所选人物的缓存。" );
            } else if( action == player_cache_action::clear ) {
                status = usage.bytes == 0 ? fp3d_ui::text( "Player model disk cache cleared.", "人物磁盘缓存已清理。" ) : fp3d_ui::text( "Some model cache entries are in use and were kept.", "部分人物缓存正在使用，已保留。" );
            } else if( action == player_cache_action::trim && usage.bytes > fp3d_vrm::game_cache_limit() ) {
                status = fp3d_ui::text( "Some model cache entries are in use, so the cache is temporarily above its size limit.", "部分人物缓存正在使用，暂时超出容量上限。" );
            }
        } catch( const std::exception & ) {
            status = fp3d_ui::text( "Could not update the player model disk cache.", "无法处理人物磁盘缓存。" );
        }
        if( std::exchange( trim_requested, false ) ) {
            start( player_cache_action::trim );
        }
    }
};

player_cache_panel &cache_panel()
{
    static player_cache_panel panel;
    return panel;
}

bool open_model_folder( const std::filesystem::path &path )
{
    if( path.empty() || !path.is_absolute() ) {
        return false;
    }
    std::error_code error;
    std::filesystem::create_directories( path, error );
    if( error || !std::filesystem::is_directory( path, error ) || error ) {
        return false;
    }
#if defined(_WIN32)
    const std::wstring folder = std::filesystem::path( path ).make_preferred().wstring();
    return reinterpret_cast<std::intptr_t>( ShellExecuteW( nullptr, L"open", folder.c_str(),
            nullptr, nullptr, SW_SHOWNORMAL ) ) > 32;
#else
    const auto source = path.generic_u8string();
    std::string uri = source.compare( 0, 2, "//" ) == 0 ? "file:" :
                      source.front() == '/' ? "file://" : "file:///";
    constexpr char digits[] = "0123456789ABCDEF";
    for( const unsigned char byte : source ) {
        if( ( byte >= 'a' && byte <= 'z' ) || ( byte >= 'A' && byte <= 'Z' ) ||
            ( byte >= '0' && byte <= '9' ) || byte == '/' || byte == ':' ||
            byte == '-' || byte == '_' || byte == '.' || byte == '~' ) {
            uri += static_cast<char>( byte );
        } else {
            uri += '%';
            uri += digits[byte >> 4];
            uri += digits[byte & 15];
        }
    }
    return SDL_OpenURL( uri.c_str() );
#endif
}
}
bool modifier_binding_editor()
{
    return editing_modifiers;
}
bool is_mode_settings_key( const input_event &event )
{
    const int key = event.get_first_input();
    return ( event.type == input_event_t::keyboard_code &&
             ( key == static_cast<int>( keycode::f5 ) || key == static_cast<int>( keycode::f6 ) ) ) ||
           ( event.type == input_event_t::keyboard_char && ( key == KEY_F( 5 ) || key == KEY_F( 6 ) ) );
}
mode next_mode( mode controls )
{
    switch( controls ) {
        case mode::original_2d: return mode::modern_2d;
        case mode::modern_2d: return mode::first_person_3d;
        case mode::first_person_3d: return mode::original_2d;
    }
    return mode::original_2d;
}

static void register_turn_inspection( input_context &profile )
{
    // Register last so existing custom movement and menu bindings keep priority.
    // Real-time X cancels work/travel. Guests use the host-authorized live list.
    if( fp3d_multiplayer::peer_view::presented || ( g && get_creature_tracker().continuous_projection() ) ) {
        return;
    }
    profile.register_action( "look", to_translation( fp3d_ui::text( "Look around / check time", "观察周围 / 查看时间" ) ) );
    profile.register_action( "listitems", to_translation( fp3d_ui::text( "Nearby items and creatures", "附近物品与生物" ) ) );
    profile.register_action( "insert", to_translation( fp3d_ui::text( "Insert item", "放入物品" ) ) );
}

input_context modern_2d_context()
{
    input_context result( "MODERN_2D", keyboard_mode::keycode );
    result.register_action( "MODERN_2D_NORTH", to_translation( fp3d_ui::text( "Modern 2D: Move North", "2D现代 向北移动" ) ) );
    result.register_action( "MODERN_2D_SOUTH", to_translation( fp3d_ui::text( "Modern 2D: Move South", "2D现代 向南移动" ) ) );
    result.register_action( "MODERN_2D_WEST", to_translation( fp3d_ui::text( "Modern 2D: Move West", "2D现代 向西移动" ) ) );
    result.register_action( "MODERN_2D_EAST", to_translation( fp3d_ui::text( "Modern 2D: Move East", "2D现代 向东移动" ) ) );
    result.register_action( "MODERN_2D_ZOOM_IN",
                            to_translation( fp3d_ui::text( "Modern 2D: Zoom In", "2D现代 放大画面" ) ) );
    result.register_action( "MODERN_2D_ZOOM_OUT",
                            to_translation( fp3d_ui::text( "Modern 2D: Zoom Out", "2D现代 缩小画面" ) ) );
    result.register_action( "MODERN_2D_WAIT", to_translation( fp3d_ui::text( "Modern 2D: Wait One Turn", "2D现代 等待一回合" ) ) );
    result.register_action( "FP3D_CROUCH", to_translation( fp3d_ui::text( "Toggle Crouch", "切换蹲伏" ) ) );
    result.register_action( "FP3D_PRONE", to_translation( fp3d_ui::text( "Toggle Prone", "切换卧伏" ) ) );
    result.register_action( "FP3D_RELOAD", to_translation( fp3d_ui::text( "Reload / Hold to Select Ammo", "换弹 / 长按选择弹药" ) ) );
    result.register_action( "FP3D_FIRE_MODE", to_translation( fp3d_ui::text( "Switch Firing Mode", "切换射击模式" ) ) );
    result.register_action( "MODERN_2D_RUN", to_translation( fp3d_ui::text( "Modern 2D: Toggle Run / Walk", "2D现代 切换奔跑 / 行走" ) ) );
    result.register_action( "FP3D_INTERACT", to_translation( fp3d_ui::text( "2D: Interact / Hold for Context Actions", "2D 交互 / 长按情境操作" ) ) );
    result.register_action( "FP3D_HIGHLIGHT", to_translation( fp3d_ui::text( "Hold to Highlight Nearby Targets", "按住高亮附近目标" ) ) );
    result.register_action( "FP3D_PANEL", to_translation( fp3d_ui::text( "Modern 2D: Survival Menu", "2D现代 综合生存面板" ) ) );
    result.register_action( "FP3D_ACTIONS", to_translation( fp3d_ui::text( "Modern 2D: Quick Actions", "2D现代 快捷行动菜单" ) ) );
    register_turn_inspection( result );
    return result;
}

input_context context()
{
    input_context result( "FP3D", keyboard_mode::keycode );
    result.register_action( "FP3D_FORWARD", to_translation( fp3d_ui::text( "3D: Move Forward (Relative to Camera)", "3D 前进（朝视角方向）" ) ) );
    result.register_action( "FP3D_BACKWARD", to_translation( fp3d_ui::text( "3D: Move Back", "3D 后退" ) ) );
    result.register_action( "FP3D_LEFT", to_translation( fp3d_ui::text( "3D: Move Left", "3D 向左移动" ) ) );
    result.register_action( "FP3D_RIGHT", to_translation( fp3d_ui::text( "3D: Move Right", "3D 向右移动" ) ) );
    result.register_action( "FP3D_BINDINGS", to_translation( fp3d_ui::text( "2D / 3D Controls", "2D / 3D 操作设置" ) ) );
    for( const auto &entry : {
             std::pair{ "FP3D_INTERACT", fp3d_ui::text( "3D: Interact / Hold for Context Actions", "3D 交互 / 长按情境操作" ) },
             std::pair{ "FP3D_PICKUP", fp3d_ui::text( "3D: Pick Up / Hold to Browse Nearby Items", "3D 拾取 / 长按附近物品" ) },
             std::pair{ "FP3D_ATTACK", fp3d_ui::text( "3D: Melee / Smash at Crosshair (Hold to Repeat)", "3D 准星近战 / 砸击（可按住）" ) },
             std::pair{ "FP3D_AIM", fp3d_ui::text( "3D: Aim / Reach Attack", "3D 瞄准 / 延伸攻击" ) },
             std::pair{ "FP3D_PANEL", fp3d_ui::text( "3D: Survival Menu", "3D 综合生存面板" ) },
             std::pair{ "FP3D_FIRE_MODE", fp3d_ui::text( "Switch Firing Mode", "切换射击模式" ) },
             std::pair{ "FP3D_RELOAD", fp3d_ui::text( "3D: Reload / Hold to Select Ammo", "3D 换弹 / 长按选择弹药" ) },
             std::pair{ "FP3D_RUN", fp3d_ui::text( "3D: Toggle Run", "3D 切换奔跑" ) },
             std::pair{ "FP3D_PRONE", fp3d_ui::text( "3D: Toggle Prone", "3D 切换卧伏" ) },
             std::pair{ "FP3D_CROUCH", fp3d_ui::text( "3D: Toggle Crouch", "3D 切换蹲姿" ) },
             std::pair{ "FP3D_MAP", fp3d_ui::text( "3D: World Map", "3D 大地图" ) },
             std::pair{ "FP3D_WAIT", fp3d_ui::text( "3D: Wait One Turn", "3D 等待一回合" ) },
             std::pair{ "FP3D_STATUS", fp3d_ui::text( "3D: Hold to Expand Status", "3D 按住展开状态" ) },
             std::pair{ "FP3D_ACTIONS", fp3d_ui::text( "3D: Quick Actions", "3D 快捷行动" ) }
         } ) {
        result.register_action( entry.first, to_translation( entry.second ) );
    }
    result.register_action( "FP3D_HIGHLIGHT", to_translation( fp3d_ui::text( "Hold to Highlight Top-Down Targets", "按住高亮俯视目标" ) ) );
    for( int slot = 1; slot <= 8; ++slot ) {
        result.register_action( "FP3D_SLOT_" + std::to_string( slot ),
                                to_translation( fp3d_ui::text( "3D: Wield Hotbar Item", "3D 快捷栏切换手持" ) ) );
    }
    result.register_action( "FP3D_SLOT_NEXT", to_translation( fp3d_ui::text( "3D: Next Hotbar Slot", "3D 下一个快捷栏" ) ) );
    result.register_action( "FP3D_SLOT_PREV", to_translation( fp3d_ui::text( "3D: Previous Hotbar Slot", "3D 上一个快捷栏" ) ) );
    register_turn_inspection( result );
    return result;
}

realtime::movement_intent resolve_realtime_movement( mode controls, float heading,
        const std::function<bool( int )> &key_held, bool run, bool crouch )
{
    const bool camera_relative = controls == mode::first_person_3d;
    const bool classic = controls == mode::original_2d;
    const std::string binding_context = classic ? "DEFAULTMODE" : camera_relative ? "FP3D" : "MODERN_2D";
    const auto held = [&]( const char *action ) {
        // Continuous controls use physical keys independently of text input mode.
        const auto &bound = inp_mngr.get_input_for_action( action, binding_context );
        return std::any_of( bound.begin(), bound.end(), [&]( const input_event & key ) {
            return key.type == input_event_t::keyboard_code && key.sequence.size() == 1 &&
                   key.modifiers.empty() && key_held( key.get_first_input() );
        } );
    };
    if( classic ) {
        const bool nw = held( "LEFTUP" );
        const bool ne = held( "RIGHTUP" );
        const bool sw = held( "LEFTDOWN" );
        const bool se = held( "RIGHTDOWN" );
        return { ( held( "RIGHT" ) || ne || se ) - ( held( "LEFT" ) || nw || sw ),
                 ( held( "DOWN" ) || sw || se ) - ( held( "UP" ) || nw || ne ),
                 run ? realtime::movement_stance::run : realtime::movement_stance::walk,
                 0.0, key_held( SDLK_SPACE ) };
    }
    const bool forward = held( camera_relative ? "FP3D_FORWARD" : "MODERN_2D_NORTH" );
    const bool back = held( camera_relative ? "FP3D_BACKWARD" : "MODERN_2D_SOUTH" );
    const bool left = held( camera_relative ? "FP3D_LEFT" : "MODERN_2D_WEST" );
    const bool right = held( camera_relative ? "FP3D_RIGHT" : "MODERN_2D_EAST" );
    realtime::movement_stance stance = realtime::movement_stance::walk;
    if( crouch ) {
        stance = realtime::movement_stance::crouch;
    } else if( run ) {
        stance = realtime::movement_stance::run;
    }
    return { right - left, back - forward, stance, camera_relative ? heading : 0.0, key_held( SDLK_SPACE ) };
}

realtime::movement_intent movement_keys::resolve( mode controls, float heading,
        const std::function<bool( int )> &key_held, bool run, bool crouch, bool in_menu )
{
    if( controls != mode::original_2d ) {
        menu_keys.clear();
    } else if( in_menu || !menu_keys.empty() ) {
        // Classic movement shares keys with list navigation and item letters.
        // Ignore each held menu key until release, even across confirm / Esc.
        for( auto it = menu_keys.begin(); it != menu_keys.end(); ) {
            if( key_held( *it ) ) {
                ++it;
            } else {
                it = menu_keys.erase( it );
            }
        }
        const auto world_key = [&]( int key ) {
            if( !key_held( key ) ) {
                return false;
            }
            if( in_menu ) {
                menu_keys.insert( key );
                return false;
            }
            return !menu_keys.count( key );
        };
        auto motion = resolve_realtime_movement( controls, heading, world_key, run, crouch );
        // A driver can brake and release the brake with a live menu open.
        motion.brake = key_held( SDLK_SPACE );
        return motion;
    }
    return resolve_realtime_movement( controls, heading, key_held, run, crouch );
}

realtime::movement_intent movement_keys::sample( mode controls, float heading,
        bool run, bool in_menu )
{
    const SDL_Keymod modifiers = SDL_GetModState();
    if( SDL_GetKeyboardFocus() == nullptr ||
        ( controls == mode::original_2d && ( modifiers & ( SDL_KMOD_SHIFT | SDL_KMOD_CTRL ) ) ) ||
        ( modifiers & ( SDL_KMOD_ALT | SDL_KMOD_GUI ) ) != 0 ) {
        return {};
    }
    int key_count = 0;
    const bool *keys = SDL_GetKeyboardState( &key_count );
    const auto key_held = [&]( int key ) {
        const SDL_Scancode code = SDL_GetScancodeFromKey( static_cast<SDL_Keycode>( key ), nullptr );
        return code != SDL_SCANCODE_UNKNOWN && code < key_count && keys[code];
    };
    return resolve( controls, heading, key_held, run, ( modifiers & SDL_KMOD_CTRL ) != 0, in_menu );
}

std::optional<int> match_peer_shortcut( const std::string &category, const std::string &action,
        unsigned modifiers, const std::function<bool( int )> &pressed )
{
    if( modifiers & SDL_KMOD_GUI ) {
        return std::nullopt;
    }
    for( const input_event &binding : inp_mngr.get_input_for_action( action, category ) ) {
        if( binding.type != input_event_t::keyboard_code || binding.sequence.size() != 1 ) {
            continue;
        }
        const int key = binding.get_first_input();
        // A modifier key can itself be bound (e.g. Left Shift for run).
        auto mod = modifiers;
        switch( key ) {
            case SDLK_LSHIFT: mod &= ~SDL_KMOD_LSHIFT; break;
            case SDLK_RSHIFT: mod &= ~SDL_KMOD_RSHIFT; break;
            case SDLK_LCTRL: mod &= ~SDL_KMOD_LCTRL; break;
            case SDLK_RCTRL: mod &= ~SDL_KMOD_RCTRL; break;
            case SDLK_LALT: mod &= ~SDL_KMOD_LALT; break;
            case SDLK_RALT: mod &= ~SDL_KMOD_RALT; break;
        }
        if( binding.modifiers.count( keymod_t::ctrl ) == static_cast<bool>( mod & SDL_KMOD_CTRL ) &&
            binding.modifiers.count( keymod_t::shift ) == static_cast<bool>( mod & SDL_KMOD_SHIFT ) &&
            binding.modifiers.count( keymod_t::alt ) == static_cast<bool>( mod & SDL_KMOD_ALT ) &&
            pressed( key ) ) {
            return key;
        }
    }
    return std::nullopt;
}

static ImGuiKey peer_imgui_key( int key )
{
    const auto code = static_cast<SDL_Keycode>( key );
    return ImGui_ImplSDL3_KeyEventToImGuiKey( code, SDL_GetScancodeFromKey( code, nullptr ) );
}

std::optional<int> peer_shortcut_pressed( const std::string &category, const std::string &action )
{
    // Match the modifiers in the same ImGui frame as the queued key press.
    const unsigned modifiers =
        ( ImGui::IsKeyDown( ImGuiKey_LeftCtrl ) ? SDL_KMOD_LCTRL : 0 ) |
        ( ImGui::IsKeyDown( ImGuiKey_RightCtrl ) ? SDL_KMOD_RCTRL : 0 ) |
        ( ImGui::IsKeyDown( ImGuiKey_LeftShift ) ? SDL_KMOD_LSHIFT : 0 ) |
        ( ImGui::IsKeyDown( ImGuiKey_RightShift ) ? SDL_KMOD_RSHIFT : 0 ) |
        ( ImGui::IsKeyDown( ImGuiKey_LeftAlt ) ? SDL_KMOD_LALT : 0 ) |
        ( ImGui::IsKeyDown( ImGuiKey_RightAlt ) ? SDL_KMOD_RALT : 0 ) |
        ( ImGui::GetIO().KeySuper ? SDL_KMOD_GUI : 0 );
    return match_peer_shortcut( category, action, modifiers, []( int key ) {
        const auto mapped = peer_imgui_key( key );
        return mapped != ImGuiKey_None && ImGui::IsKeyPressed( mapped, false );
    } );
}

bool peer_key_down( int key )
{
    const auto mapped = peer_imgui_key( key );
    return mapped != ImGuiKey_None && ImGui::IsKeyDown( mapped );
}

bool peer_key_released( int key )
{
    const auto mapped = peer_imgui_key( key );
    return mapped != ImGuiKey_None && ImGui::IsKeyReleased( mapped );
}

std::string resolve( mode controls, const input_event &event, float yaw, bool driving )
{
    if( driving && controls != mode::original_2d && event.type == input_event_t::keyboard_code &&
        event.modifiers.empty() ) {
        switch( event.get_first_input() ) {
            case 'w': return action_ident( ACTION_MOVE_FORTH );
            case 's': return action_ident( ACTION_MOVE_BACK );
            case 'a': return action_ident( ACTION_MOVE_LEFT );
            case 'd': return action_ident( ACTION_MOVE_RIGHT );
            case 'h': return action_ident( ACTION_SMASH );
            case 'e': return action_ident( ACTION_CONTROL_VEHICLE );
            case 'q': return "FP3D_VEHICLE_DEVICES";
            default: break;
        }
    }
    if( controls == mode::modern_2d ) {
        const auto command = modern_2d_context().input_to_action( event );
        if( command == "look" || command == "listitems" || command == "insert" ||
            command == "FP3D_PANEL" || command == "FP3D_ACTIONS" ) {
            return command;
        }
        if( command == "MODERN_2D_ZOOM_IN" ) {
            return action_ident( ACTION_ZOOM_IN );
        }
        if( command == "MODERN_2D_ZOOM_OUT" ) {
            return action_ident( ACTION_ZOOM_OUT );
        }
        if( command == "FP3D_RELOAD" ) {
            return action_ident( ACTION_RELOAD_WIELDED );
        }
        if( command == "MODERN_2D_WAIT" ) {
            return action_ident( ACTION_PAUSE );
        }
        if( command == "FP3D_FIRE_MODE" ) {
            return action_ident( ACTION_SELECT_FIRE_MODE );
        }
        if( command == "MODERN_2D_RUN" ) {
            return action_ident( ACTION_TOGGLE_RUN );
        }
        if( command == "FP3D_CROUCH" || command == "FP3D_PRONE" ) {
            return action_ident( command == "FP3D_CROUCH" ? ACTION_TOGGLE_CROUCH : ACTION_TOGGLE_PRONE );
        }
        for( const auto &entry : {
                 std::pair{ "MODERN_2D_NORTH", tripoint_rel_ms::north },
                 std::pair{ "MODERN_2D_SOUTH", tripoint_rel_ms::south },
                 std::pair{ "MODERN_2D_WEST", tripoint_rel_ms::west },
                 std::pair{ "MODERN_2D_EAST", tripoint_rel_ms::east }
             } ) {
            if( command == entry.first ) {
                return action_ident( get_movement_action_from_delta( entry.second,
                                     driving ? iso_rotate::no : iso_rotate::yes ) );
            }
        }
        return {};
    }
    if( controls != mode::first_person_3d ) {
        return {};
    }
    const auto profile = context();
    std::string command = profile.input_to_action( event );
    if( command == "ERROR" && !event.modifiers.count( keymod_t::alt ) ) {
        auto movement_event = event;
        movement_event.modifiers.erase( keymod_t::shift );
        movement_event.modifiers.erase( keymod_t::ctrl );
        const auto unmodified = profile.input_to_action( movement_event );
        if( unmodified == "FP3D_FORWARD" || unmodified == "FP3D_BACKWARD" ||
            unmodified == "FP3D_LEFT" || unmodified == "FP3D_RIGHT" ) {
            command = unmodified;
        }
    }
    int forward = 0;
    int right = 0;
    if( command == "FP3D_FORWARD" ) {
        forward = 1;
    } else if( command == "FP3D_BACKWARD" ) {
        forward = -1;
    } else if( command == "FP3D_LEFT" ) {
        right = -1;
    } else if( command == "FP3D_RIGHT" ) {
        right = 1;
    } else if( command == "FP3D_BINDINGS" ) {
        return action_ident( ACTION_KEYBINDINGS );
    } else {
        for( const auto &entry : {
                 std::pair{ "FP3D_RELOAD", ACTION_RELOAD_WIELDED },
                 std::pair{ "FP3D_FIRE_MODE", ACTION_SELECT_FIRE_MODE },
                 std::pair{ "FP3D_RUN", ACTION_TOGGLE_RUN },
                 std::pair{ "FP3D_CROUCH", ACTION_TOGGLE_CROUCH },
                 std::pair{ "FP3D_PRONE", ACTION_TOGGLE_PRONE },
                 std::pair{ "FP3D_WAIT", ACTION_PAUSE }
             } ) {
            if( command == entry.first ) {
                return action_ident( entry.second );
            }
        }
        if( command == "look" || command == "listitems" || command == "insert" ||
            command == "FP3D_PANEL" || command == "FP3D_MAP" || command == "FP3D_ACTIONS" ||
            command.compare( 0, 10, "FP3D_SLOT_" ) == 0 ) {
            return command;
        }
        return {};
    }
    return action_ident( get_movement_action_from_delta(
                             driving ? tripoint_rel_ms( right, -forward, 0 ) : fp3d_camera::movement( yaw, forward, right ),
                             driving ? iso_rotate::no : iso_rotate::yes ) );
}

vehicle *vehicle_controls_at( const avatar &you, const map &here )
{
    if( you.is_dead_state() ) {
        return nullptr;
    }
    if( you.in_vehicle && get_creature_tracker().continuous_projection() ) {
        vehicle *car = realtime::passenger_vehicle( here, you );
        if( !car || car->is_appliance() ) {
            return nullptr;
        }
        const int seat = realtime::passenger_seat( *car, you );
        if( seat < 0 ) {
            return nullptr;
        }
        const auto mount = car->part( seat ).mount;
        if( car->avail_part_with_feature( mount, "CONTROLS" ) >= 0 ||
            ( car->avail_part_with_feature( mount, "CONTROL_ANIMAL" ) >= 0 &&
              car->has_engine_type( itype_id( "animal" ), false ) && car->get_harnessed_animal( here ) ) ) {
            return car;
        }
        return nullptr;
    }
    const auto vp = here.veh_at( you.pos_bub( here ) );
    if( !vp || vp->vehicle().is_appliance() ) { return nullptr; }
    vehicle &car = vp->vehicle();
    static const itype_id animal( "animal" );
    if( vp.avail_part_with_feature( "CONTROLS" ) ||
        ( vp.avail_part_with_feature( "CONTROL_ANIMAL" ) && car.has_engine_type( animal, false ) &&
          car.get_harnessed_animal( here ) ) ) {
        return &car;
    }
    return nullptr;
}

bool vehicle_controls()
{
    avatar &you = get_avatar();
    if( you.is_dead_state() ) { return false; }
    map &here = get_map();
    if( const vehicle *local = vehicle_controls_at( you, here );
        local && you.controlling_vehicle && local->player_in_control( here, you ) ) {
        return true;
    }
    return g && g->remoteveh();
}

void register_world_actions( input_context &world )
{
    for( const char *command : {
             "FP3D_INTERACT", "FP3D_INTERACT_LONG", "FP3D_PICKUP",
             "FP3D_PICKUP_LONG", "FP3D_RELOAD_LONG", "FP3D_ATTACK", "FP3D_AIM", "FP3D_PANEL", "FP3D_MAP", "FP3D_ACTIONS",
             "FP3D_VEHICLE_DEVICES"
         } ) {
        world.register_action( command );
    }
    for( int slot = 1; slot <= 8; ++slot ) {
        world.register_action( "FP3D_SLOT_" + std::to_string( slot ) );
    }
    world.register_action( "FP3D_SLOT_NEXT" );
    world.register_action( "FP3D_SLOT_PREV" );
}

gestures &world_gestures()
{
    static gestures value;
    return value;
}

bool gestures::mouse_button( unsigned button, bool down, unsigned now )
{
    std::pair<MouseInput, MouseInput> keys;
    switch( button ) {
        case SDL_BUTTON_LEFT:
            keys = { MouseInput::LeftButtonPressed, MouseInput::LeftButtonReleased };
            break;
        case SDL_BUTTON_RIGHT:
            keys = { MouseInput::RightButtonPressed, MouseInput::RightButtonReleased };
            break;
        case SDL_BUTTON_X1:
            keys = { MouseInput::X1ButtonPressed, MouseInput::X1ButtonReleased };
            break;
        case SDL_BUTTON_X2:
            keys = { MouseInput::X2ButtonPressed, MouseInput::X2ButtonReleased };
            break;
        default:
            return false;
    }
    const input_event pressed( keys.first, input_event_t::mouse );
    const input_event released( keys.second, input_event_t::mouse );
    if( !down ) {
        return event( pressed, false, now ) || event( released, false, now );
    }
    // Native preferences name both edges. In 3D they identify one physical
    // button; timing belongs to gestures. A pressed binding wins conflicts.
    return context().input_to_action( pressed ) != "ERROR" ?
           event( pressed, true, now ) : event( released, true, now );
}

bool gestures::event( const input_event &input, bool down, unsigned now, mode profile )
{
    if( profile == mode::original_2d || input.sequence.empty() ) {
        return false;
    }
    const auto key = std::make_pair( input.type, input.get_first_input() );
    if( !down ) {
        const auto it = buttons.find( key );
        if( it == buttons.end() ) {
            return false;
        }
        if( it->second.command == "FP3D_STATUS" ) {
            expanded = false;
        } else if( !it->second.fired && pending.size() < 4 ) {
            if( it->second.command == "FP3D_RELOAD" ) {
                // Both edges may arrive before the next frame.
                pending.push_back( now - it->second.started >= hold_delay_ms ?
                                   "FP3D_RELOAD_LONG" : action_ident( ACTION_RELOAD_WIELDED ) );
            } else {
                pending.push_back( it->second.command );
            }
        }
        buttons.erase( it );
        return true;
    }
    const auto bindings = profile == mode::modern_2d ? modern_2d_context() : context();
    const std::string command = bindings.input_to_action( input );
    // Keyboard commands continue through the native dispatcher. Mouse buttons
    // are consumed by the compositor, so queue their rebound one-shot actions.
    const bool mouse_action = input.type == input_event_t::mouse &&
                              ( command == "FP3D_PANEL" || command == "FP3D_MAP" || command == "FP3D_ACTIONS" ||
                                command == "FP3D_RELOAD" || command == "FP3D_WAIT" || command == "FP3D_BINDINGS" ||
                                command.compare( 0, 10, "FP3D_SLOT_" ) == 0 );
    if( !mouse_action && command != "FP3D_RELOAD" && command != "FP3D_INTERACT" && command != "FP3D_PICKUP" &&
        command != "FP3D_ATTACK" && command != "FP3D_AIM" && command != "FP3D_STATUS" && command != "FP3D_RUN" &&
        command != "FP3D_CROUCH" && command != "FP3D_PRONE" ) {
        return false;
    }
    if( buttons.count( key ) ) {
        return true;
    }
    const bool immediate = mouse_action || command == "FP3D_ATTACK" || command == "FP3D_AIM" ||
                           command == "FP3D_STATUS" || command == "FP3D_RUN" || command == "FP3D_CROUCH" ||
                           command == "FP3D_PRONE";
    buttons.emplace( key, held{ command, now, immediate } );
    if( command == "FP3D_STATUS" ) {
        expanded = true;
    } else if( immediate && pending.size() < 4 ) {
        pending.push_back( mouse_action || command == "FP3D_RUN" || command == "FP3D_CROUCH" ||
                           command == "FP3D_PRONE" ? resolve( profile, input, 0 ) : command );
    }
    return true;
}

std::string gestures::poll( unsigned now )
{
    if( !pending.empty() ) {
        std::string command = std::move( pending.front() );
        pending.pop_front();
        return command;
    }
    for( auto &entry : buttons ) {
        auto &button = entry.second;
        const unsigned delay = button.command == "FP3D_ATTACK" ? 250 : hold_delay_ms;
        if( now - button.started < delay ) {
            continue;
        }
        if( button.command == "FP3D_ATTACK" ) {
            button.started = now;
            return button.command; // At most once per native action request.
        }
        if( !button.fired && ( button.command == "FP3D_INTERACT" || button.command == "FP3D_PICKUP" ||
                               button.command == "FP3D_RELOAD" ) ) {
            button.fired = true;
            return button.command + "_LONG";
        }
    }
    return {};
}

void gestures::cancel()
{
    buttons.clear();
    pending.clear();
    expanded = false;
}

void gestures::set_hold_delay( int milliseconds )
{
    const unsigned next = std::clamp( milliseconds, 100, 1000 );
    if( hold_delay_ms != next ) {
        cancel();
        hold_delay_ms = next;
    }
}

namespace
{
class mode_settings : public cataimgui::window
{
        int &view;
        int &keys;
        int &style;
        enum result_code { cancel = -1, apply = 1, edit_classic, edit_modern_2d, edit_modern_3d,
                           graphics_options };
        static constexpr std::array<const char *, 3> mode_options = {
            "FP3D_VIEW", "FP3D_CONTROLS", "FP3D_UI_STYLE"
        };
        int page = 0;
        std::optional<fp3d_hud_layout::layout> hud_layout_draft;
        std::optional<fp3d_hud_layout::panel> selected_panel;
        std::optional<fp3d_hud_layout::widget> dragging_panel;
        ImVec2 drag_offset{};
        bool place_selected_panel = false;
        bool hud_layout_save_failed = false;
        std::optional<fp3d_hud_layout::panel> size_panel;

#if defined(_WIN32)
        static constexpr int api_page = 8;
        fp3d_ai_api::settings api_saved;
        fp3d_ai_api::settings api_draft;
        bool api_loaded = false;
        bool api_load_failed = false;
        bool api_save_failed = false;
        std::shared_future<fp3d_ai_api::test_result> api_test;
        std::optional<fp3d_ai_api::test_result> api_test_outcome;
#endif
        int result = cancel;
        int camera_mode = static_cast<int>( fp3d_compositor::preferred_camera() );
        bool focus_window = true;
        std::array<bool, 3> use_defaults{};
        std::vector<fp3d_shaderpacks::entry> shader_entries;
        std::string scan_message;
        std::shared_ptr<const fp3d_iris::pack_source> iris_settings_source;
        std::vector<std::string> iris_screen_path;
        fp3d_iris::shader_configuration iris_settings_draft;
        bool iris_settings_write_failed = false;
        bool options_write_failed = false;
        bool slider_save_pending = false;
        std::string player_model_message;
        std::optional<std::string> player_model_failed_folder;
        std::optional<bool> player_model_copy_result;
        int player_preview_action = 0;
        int player_preview_activity = 0;
        float player_preview_yaw = 0.f;
        float player_preview_zoom = 1.f;
        float player_preview_drag_yaw = 0.f;

        cataimgui::bounds get_bounds() override {
            return { -1, -1, .85f, .85f };
        }

        void save_slider_changes() {
            if( slider_save_pending ) {
                options_write_failed = !get_options().save();
                slider_save_pending = false;
            }
        }

        void finish( result_code value ) {
            // Esc can close the dialog while a slider is still active.
            save_slider_changes();
            result = value;
            is_open = false;
        }

        void scan_shaders() {
            shader_entries = fp3d_shaderpacks::scan( &scan_message );
            if( scan_message.empty() ) {
                scan_message = fp3d_ui::text( "Shader pack list refreshed.", "光影包列表已刷新" );
            }
        }

        void sync_iris_settings( const fp3d_shaderpacks::iris_selection &selection ) {
            const auto &source = selection.source;
            if( !source || !iris_settings_source || source->path != iris_settings_source->path ||
                !( source->configuration == iris_settings_source->configuration ) ) {
                iris_settings_draft = source ? source->configuration : fp3d_iris::shader_configuration{};
                iris_screen_path.clear();
                iris_settings_write_failed = false;
            }
            iris_settings_source = source;
        }

        bool save_iris_settings() {
            if( !iris_settings_source || !iris_settings_source->error.empty() ||
                ( iris_settings_draft == iris_settings_source->configuration &&
                  iris_settings_source->configuration_warning.empty() ) ) {
                return true;
            }
            // Only save a draft to the pack it was edited for, even from another
            // settings tab. A renderer-only recompile does not discard edits.
            const auto current = fp3d_shaderpacks::selected_iris_pack();
            iris_settings_write_failed = !current.source ||
                                         current.source->path != iris_settings_source->path ||
                                         !( current.source->configuration == iris_settings_source->configuration ) ||
                                         !fp3d_shaderpacks::apply_iris_configuration( iris_settings_draft );
            if( !iris_settings_write_failed ) {
                iris_settings_source = fp3d_shaderpacks::selected_iris_pack().source;
            }
            return !iris_settings_write_failed;
        }

        void apply_mode_settings() {
            if( !save_iris_settings() ) {
                return;
            }
#if defined(_WIN32)
            if( !( api_draft == api_saved ) ) {
                api_save_failed = !fp3d_ai_api::save( api_draft );
                if( api_save_failed ) {
                    page = api_page;
                    return;
                }
                api_saved = api_draft;
            }
#endif
            finish( apply );
        }

#if defined(_WIN32)
        void draw_api_page() {
            ImGui::TextWrapped( "%s", fp3d_ui::text(
                "Multiplayer NPC dialogue uses only the host's API and credits. Guest messages and enabled game context are sent to the host's provider.",
                "多人模式的 NPC AI 对话只调用房主的 API，消耗房主的额度。访客输入的对话和房主勾选的游戏信息会发送给房主的 API 服务商。" ) );
            const auto &room = fp3d_multiplayer::view();
            if( room.status == fp3d_multiplayer::connection::connected && !room.host ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text(
                    "The host sets permissions for NPCs near guests. Your local API is not used in this room.",
                    "访客附近的 NPC 能否进行 AI 对话由房主设置。本房间不会调用你的本地 API。" ) );
                return;
            }
            if( !api_loaded ) {
                const auto config = fp3d_ai_api::load();
                api_load_failed = !config;
                if( config ) {
                    api_saved = api_draft = *config;
                }
                api_loaded = true;
            }

            if( api_test.valid() && api_test.wait_for( std::chrono::seconds( 0 ) ) ==
                std::future_status::ready ) {
                try {
                    api_test_outcome = api_test.get();
                } catch( const std::exception & ) {
                    api_test_outcome = fp3d_ai_api::test_result{ fp3d_ai_api::test_status::network_error };
                }
                api_test = {};
            }

            bool changed = false;
            ImGui::TextUnformatted( fp3d_ui::text( "API Key", "API 密钥" ) );
            ImGui::SetNextItemWidth( -1 );
            changed |= ImGui::InputText( "##api_key", &api_draft.api_key, ImGuiInputTextFlags_Password );
            ImGui::TextUnformatted( fp3d_ui::text( "API URL", "调用网址" ) );
            ImGui::SetNextItemWidth( -1 );
            changed |= ImGui::InputTextWithHint( "##api_url", "https://api.example.com/v1", &api_draft.base_url );
            ImGui::TextUnformatted( fp3d_ui::text( "Model Name", "模型名称" ) );
            ImGui::SetNextItemWidth( -1 );
            changed |= ImGui::InputText( "##api_model", &api_draft.model );
            if( changed ) {
                api_test = {};
                api_test_outcome.reset();
                api_save_failed = false;
            }

            ImGui::Spacing();
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Enter an OpenAI-compatible base URL or a full Chat Completions URL. The test sends a short request to the selected model and may use API credits.",
                                "填写兼容 OpenAI 的基础网址或完整的 Chat Completions 地址。测试会向所选模型发送一条短请求，可能消耗 API 额度。" ) );
            const bool running = api_test_running();
            ImGui::BeginDisabled( running );
            if( ImGui::Button( fp3d_ui::text( "Test Connection", "连接测试" ) ) ) {
                api_test_outcome.reset();
                try {
                    api_connection_test = std::async( std::launch::async, fp3d_ai_api::test_connection,
                                                      api_draft ).share();
                    api_test = api_connection_test;
                } catch( const std::exception & ) {
                    api_test_outcome = fp3d_ai_api::test_result{ fp3d_ai_api::test_status::network_error };
                }
            }
            ImGui::EndDisabled();

            if( running || api_test.valid() ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Testing connection…", "正在测试连接…" ) );
            } else if( api_test_outcome ) {
                ImGui::TextWrapped( "%s", api_test_message( *api_test_outcome ) );
                if( api_test_outcome->http_status > 0 &&
                    api_test_outcome->status != fp3d_ai_api::test_status::success ) {
                    ImGui::TextDisabled( "HTTP %u", api_test_outcome->http_status );
                }
            }
            ImGui::Spacing();
            draw_api_request_log();
            ImGui::Separator();
            ImGui::TextUnformatted( fp3d_ui::text( "NPC AI Dialogue", "NPC AI 对话" ) );
            changed |= ImGui::Checkbox( fp3d_ui::text( "Enable NPC AI dialogue", "启用 NPC AI 对话" ),
                                        &api_draft.dialogue_enabled );
            changed |= ImGui::Checkbox( fp3d_ui::text( "Multiplayer: allow AI dialogue near guests",
                                        "多人模式下允许其他玩家附近的 NPC 进行 AI 对话" ),
                                        &api_draft.guest_dialogue );
            ImGui::TextWrapped( "%s", fp3d_ui::text(
                "Host setting. Turn off to limit autonomous chatter to the host's area and disable guest free dialogue. Normal NPC dialogue stays available.",
                "由房主设置。关闭后仅房主附近的 NPC 会自主闲聊，访客不能使用 AI 自由对话。原版对话不受影响。" ) );
            changed |= ImGui::Checkbox( fp3d_ui::text( "Nearby NPC conversations", "附近 NPC 自主聊天" ),
                                        &api_draft.ambient_chat );
            changed |= ImGui::Checkbox( fp3d_ui::text( "Player free dialogue", "玩家自由对话" ),
                                        &api_draft.player_chat );
            changed |= ImGui::Checkbox( fp3d_ui::text( "Allow social and gameplay effects", "允许对话影响态度和行为" ),
                                        &api_draft.social_effects );
            changed |= ImGui::Checkbox( fp3d_ui::text( "Keep original NPC chatter", "保留原版 NPC 闲聊" ),
                                        &api_draft.vanilla_chatter );
            changed |= ImGui::Checkbox( fp3d_ui::text( "Pause chatter during player activities", "玩家执行活动时暂停闲聊" ),
                                        &api_draft.pause_during_activities );
            if( ImGui::TreeNode( fp3d_ui::text( "Chatter frequency", "闲聊频率" ) ) ) {
                changed |= ImGui::SliderInt( fp3d_ui::text( "Maximum NPCs", "同时参与的 NPC 上限" ),
                                            &api_draft.max_npcs, 2, 5 );
                changed |= ImGui::SliderInt( fp3d_ui::text( "Range in tiles", "交谈范围（格）" ),
                                            &api_draft.radius, 2, 20 );
                changed |= ImGui::SliderInt( fp3d_ui::text( "Cooldown in turns", "冷却（回合）" ),
                                            &api_draft.cooldown_turns, 5, 300 );
                changed |= ImGui::SliderInt( fp3d_ui::text( "Background requests per minute", "每分钟后台请求上限" ),
                                            &api_draft.ambient_per_minute, 1, 10 );
                ImGui::TreePop();
            }
            if( ImGui::TreeNode( fp3d_ui::text( "Context shared with the provider", "发送给 API 的游戏信息" ) ) ) {
                using fp3d_ai_api::context_field;
                const std::array<std::pair<context_field, const char *>,
                      fp3d_ai_api::context_count> contexts = {{
                    { context_field::surroundings, fp3d_ui::text( "Surroundings", "周围环境" ) },
                    { context_field::visible_nearby_creatures,
                      fp3d_ui::text( "Visible Nearby Creatures", "可见的周围生物状态" ) },
                    { context_field::temperature, fp3d_ui::text( "Temperature", "温度" ) },
                    { context_field::weather, fp3d_ui::text( "Weather", "天气" ) },
                    { context_field::game_time, fp3d_ui::text( "Game time", "游戏时间" ) },
                    { context_field::personality, fp3d_ui::text( "Personality", "性格" ) },
                    { context_field::condition, fp3d_ui::text( "Physical state", "身体状态" ) },
                    { context_field::activity, fp3d_ui::text( "Current activity", "当前行动" ) },
                    { context_field::equipment, fp3d_ui::text( "Equipment", "装备" ) },
                    { context_field::visible_player_equipment,
                      fp3d_ui::text( "Visible Player Equipment", "可见的玩家装备" ) },
                    { context_field::inventory, fp3d_ui::text( "Inventory", "随身物品" ) },
                    { context_field::relations, fp3d_ui::text( "Relationships", "关系和态度" ) },
                    { context_field::history, fp3d_ui::text( "Recent conversations", "近期对话" ) },
                    { context_field::long_term_memory, fp3d_ui::text( "NPC long-term memory", "NPC 长期记忆" ) }
                }};
                for( const auto &[field, label] : contexts ) {
                    bool enabled = api_draft.includes( field );
                    if( ImGui::Checkbox( label, &enabled ) ) {
                        api_draft.context ^= 1 << field;
                        changed = true;
                    }
                }
                ImGui::TreePop();
            }
            if( ImGui::TreeNode( fp3d_ui::text( "System prompt", "系统提示词" ) ) ) {
                std::string prompt = api_draft.system_prompt.empty() ?
                                     fp3d_npc_dialogue::default_prompt() : api_draft.system_prompt;
                if( ImGui::InputTextMultiline( "##npc_system_prompt", &prompt, ImVec2( -1, 125 ),
                                              ImGuiInputTextFlags_CddaSoftWrap ) ) {
                    api_draft.system_prompt = utf8_truncate( prompt, fp3d_npc_dialogue::max_prompt_bytes );
                    changed = true;
                }
                if( ImGui::Button( fp3d_ui::text( "Restore default prompt", "恢复默认提示词" ) ) ) {
                    api_draft.system_prompt.clear();
                    changed = true;
                }
                ImGui::TreePop();
            }
            if( changed ) {
                api_save_failed = false;
            }
            if( api_load_failed ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Could not load saved API settings. Enter them again and apply.",
                                    "无法读取已保存的 API 设置，请重新填写并应用。" ) );
            }
            if( api_save_failed ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Could not save API settings.", "无法保存 API 设置。" ) );
            }
        }
#endif

        void draw_iris_settings( const fp3d_iris::pack_source &pack ) {
#if defined(LOCALIZE)
            const auto language = TranslationManager::GetInstance().GetCurrentLanguage();
#else
            const std::string language = "en_us";
#endif
            const auto label = [&]( const std::string &key, const std::string &fallback ) {
                return fp3d_iris::shader_setting_label( pack.properties, language, key, fallback );
            };
            if( !pack.configuration_warning.empty() ) {
                ImGui::TextWrapped( "%s", pack.configuration_warning.c_str() );
            }
            if( !pack.settings.diagnostics.empty() &&
                ImGui::TreeNode( fp3d_ui::text( "Option Diagnostics", "选项诊断" ) ) ) {
                for( const auto &diagnostic : pack.settings.diagnostics ) {
                    ImGui::TextWrapped( "%s", diagnostic.c_str() );
                }
                ImGui::TreePop();
            }
            if( pack.settings.options.empty() && pack.settings.profiles.empty() &&
                pack.configuration_warning.empty() ) {
                return;
            }
            ImGui::SeparatorText( fp3d_ui::text( "Shader Pack Settings", "光影包设置" ) );
            if( !iris_screen_path.empty() ) {
                if( ImGui::Button( fp3d_ui::text( "Back", "返回上一级" ) ) ) {
                    iris_screen_path.pop_back();
                } else {
                    ImGui::SameLine();
                    const auto &name = iris_screen_path.back();
                    ImGui::TextUnformatted( label( "screen." + name, name ).c_str() );
                }
            }
            const std::string screen = iris_screen_path.empty() ? "" : iris_screen_path.back();
            const auto layout = pack.properties.screens.find( screen );
            std::vector<std::string> items;
            if( layout != pack.properties.screens.end() ) {
                for( const auto &entry : layout->second ) {
                    if( entry != "*" ) {
                        items.push_back( entry );
                        continue;
                    }
                    for( const auto &[name, option] : pack.settings.options ) {
                        const bool assigned = std::any_of( pack.properties.screens.begin(),
                        pack.properties.screens.end(), [&]( const auto &page ) {
                            return std::find( page.second.begin(), page.second.end(), name ) != page.second.end();
                        } );
                        if( !assigned ) {
                            items.push_back( name );
                        }
                    }
                }
            } else {
                items.emplace_back( "<profile>" );
                for( const auto &[name, option] : pack.settings.options ) {
                    items.push_back( name );
                }
            }
            const auto desired = pack.properties.screen_columns.find( screen );
            const int columns = std::clamp( desired == pack.properties.screen_columns.end() ? 2 : desired->second,
                                           1, std::max( 1, static_cast<int>( ImGui::GetContentRegionAvail().x / 200 ) ) );
            ImGui::PushID( screen.c_str() );
            if( !items.empty() && ImGui::BeginTable( "##iris_settings", columns,
                    ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings ) ) {
                for( size_t index = 0; index < items.size(); ++index ) {
                    const auto &item = items[index];
                    if( fp3d_iris::shader_menu_item_hidden( pack, item ) ) {
                        continue;
                    }
                    const auto option = pack.settings.options.find( item );
                    const bool subpage = item.size() > 2 && item.front() == '[' && item.back() == ']';
                    if( option == pack.settings.options.end() && !subpage && item != "<empty>" &&
                        ( item != "<profile>" || pack.settings.profiles.empty() ) ) {
                        continue;
                    }
                    ImGui::TableNextColumn();
                    ImGui::PushID( static_cast<int>( index ) );
                    if( item == "<profile>" ) {
                        const auto profile_name = [&]( const std::string &name ) {
                            return name.empty() ? std::string( fp3d_ui::text( "Defaults", "默认设置" ) ) : label( "profile." + name, name );
                        };
                        const auto current = profile_name( iris_settings_draft.profile );
                        ImGui::TextUnformatted( fp3d_ui::text( "Shader Preset", "光影预设" ) );
                        ImGui::SetNextItemWidth( -1 );
                        if( ImGui::BeginCombo( "##preset", current.c_str() ) ) {
                            if( ImGui::Selectable( fp3d_ui::text( "Defaults", "默认设置" ), iris_settings_draft.profile.empty() ) ) {
                                iris_settings_draft = {};
                            }
                            std::vector<std::string> ordered;
                            const auto add_profile = [&]( const std::string &name ) {
                                if( !pack.settings.profiles.count( name ) ||
                                    std::find( ordered.begin(), ordered.end(), name ) != ordered.end() ) {
                                    return;
                                }
                                ordered.push_back( name );
                                ImGui::PushID( name.c_str() );
                                if( ImGui::Selectable( profile_name( name ).c_str(),
                                                       iris_settings_draft.profile == name ) ) {
                                    iris_settings_draft = { name, {} };
                                }
                                ImGui::PopID();
                            };
                            const auto profiles = pack.properties.documents.find( "shaders.properties" );
                            if( profiles != pack.properties.documents.end() ) {
                                for( const auto &entry : profiles->second ) {
                                    if( entry.key.compare( 0, 8, "profile." ) == 0 ) {
                                        add_profile( entry.key.substr( 8 ) );
                                    }
                                }
                            }
                            for( const auto &[name, profile] : pack.settings.profiles ) {
                                add_profile( name );
                            }
                            ImGui::EndCombo();
                        }
                    } else if( subpage ) {
                        const auto name = item.substr( 1, item.size() - 2 );
                        const bool available = pack.properties.screens.count( name ) &&
                                               std::find( iris_screen_path.begin(), iris_screen_path.end(), name ) ==
                                               iris_screen_path.end();
                        ImGui::BeginDisabled( !available );
                        if( ImGui::Button( ( label( "screen." + name, name ) + " >###subpage" ).c_str(),
                                           ImVec2( -1, 0 ) ) ) {
                            iris_screen_path.push_back( name );
                        }
                        ImGui::EndDisabled();
                    } else if( option != pack.settings.options.end() ) {
                        draw_iris_option( pack, item, option->second, language );
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::PopID();

            ImGui::BeginDisabled( iris_settings_draft == pack.configuration && pack.configuration_warning.empty() );
            if( ImGui::Button( fp3d_ui::text( "Apply and Save", "应用并保存" ) ) ) {
                save_iris_settings();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if( ImGui::Button( fp3d_ui::text( "Restore Defaults", "恢复默认值" ) ) ) {
                iris_settings_draft = {};
                iris_settings_write_failed = false;
            }
        }

        void draw_iris_option( const fp3d_iris::pack_source &pack, const std::string &name,
                               const fp3d_iris::shader_option &option, const std::string &language ) {
            const auto label = [&]( const std::string &key, const std::string &fallback ) {
                return fp3d_iris::shader_setting_label( pack.properties, language, key, fallback );
            };
            const std::string option_label = name == "VANILLA_SUN" ?
                                             fp3d_ui::text( "Native Sun Disc", "原生太阳圆盘" ) :
                                             name == "VANILLA_MOON" ?
                                             fp3d_ui::text( "Native Moon Disc", "原生月亮圆盘" ) :
                                             label( "option." + name, name );
            const std::string tooltip = label( "option." + name + ".comment", option.description );
            const auto profile = pack.settings.profiles.find( iris_settings_draft.profile );
            std::string base = option.default_value;
            if( profile != pack.settings.profiles.end() ) {
                const auto assigned = profile->second.values.find( name );
                if( assigned != profile->second.values.end() ) {
                    base = assigned->second;
                }
            }
            const auto override = iris_settings_draft.overrides.find( name );
            const std::string value = override == iris_settings_draft.overrides.end() ? base : override->second;
            std::string changed = value;
            if( option.toggle ) {
                bool checked = value == "true";
                if( ImGui::Checkbox( ( option_label + "###option" ).c_str(), &checked ) ) {
                    changed = checked ? "true" : "false";
                }
                if( !tooltip.empty() ) {
                    ImGui::SetItemTooltip( "%s", tooltip.c_str() );
                }
            } else {
                const auto value_label = [&]( const std::string &item ) {
                    return label( "value." + name + "." + item, item );
                };
                ImGui::TextUnformatted( option_label.c_str() );
                if( !tooltip.empty() ) {
                    ImGui::SetItemTooltip( "%s", tooltip.c_str() );
                }
                ImGui::SetNextItemWidth( -1 );
                if( std::find( pack.properties.sliders.begin(), pack.properties.sliders.end(), name ) !=
                    pack.properties.sliders.end() ) {
                    int index = std::find( option.values.begin(), option.values.end(), value ) - option.values.begin();
                    if( ImGui::SliderInt( "##option", &index, 0, option.values.size() - 1, "",
                                          ImGuiSliderFlags_NoInput ) ) {
                        changed = option.values[index];
                    }
                    ImGui::TextUnformatted( value_label( changed ).c_str() );
                } else if( ImGui::BeginCombo( "##option", value_label( value ).c_str() ) ) {
                    for( const auto &item : option.values ) {
                        ImGui::PushID( item.c_str() );
                        if( ImGui::Selectable( value_label( item ).c_str(), value == item ) ) {
                            changed = item;
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            if( changed != value ) {
                if( changed == base ) {
                    iris_settings_draft.overrides.erase( name );
                } else {
                    iris_settings_draft.overrides[name] = std::move( changed );
                }
            }
        }

        bool draw_option_checkbox( const char *label, const char *name ) {
            bool enabled = get_option<bool>( name );
            if( !ImGui::Checkbox( label, &enabled ) ) {
                return false;
            }
            get_options().get_option( name ).setValue( std::string( enabled ? "true" : "false" ) );
            return true;
        }

        bool draw_render_scaling_options() {
            bool changed = false;
            const std::string upscaler = get_option<std::string>( "FP3D_UPSCALE" );
            int upscale_choice = upscaler == "fsr2" ? 1 : upscaler == "fsr3" ? 2 : 0;
            ImGui::TextUnformatted( fp3d_ui::text( "3D Upscaling", "3D 超分" ) );
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::Combo( "##fp3d_upscale", &upscale_choice,
                              fp3d_ui::text( "Off\0FSR 2: Quality (Experimental)\0FSR 3.1: Quality (Experimental, Upscaling Only)\0", "关闭\0FSR 2：质量（实验）\0FSR 3.1：质量（实验，仅超分）\0" ) ) ) {
                constexpr std::array<const char *, 3> keys{ "off", "fsr2", "fsr3" };
                get_options().get_option( "FP3D_UPSCALE" ).setValue( keys[upscale_choice] );
                changed = true;
            }
            changed |= draw_option_checkbox(
                           fp3d_ui::text( "FSR 3.1 Frame Generation (Experimental)", "FSR 3.1 插帧（实验）" ),
                           "FP3D_FRAMEGEN" );
            ImGui::SetItemTooltip( "%s", fp3d_ui::text(
                                       "Requires at least 90 Hz, a stable base frame rate, and a compatible shader pack when Iris is active.",
                                       "需要至少 90 Hz 的显示模式和稳定的基础帧率。开启 Iris 时还需要兼容的光影包。" ) );
            return changed;
        }

        void draw_shader_page() {
            if( shader_entries.empty() ) {
                scan_shaders();
                if( scan_message == fp3d_ui::text( "Shader pack list refreshed.", "光影包列表已刷新" ) ) {
                    scan_message.clear();
                }
            }
            ImGui::TextWrapped( fp3d_ui::text( "Shaders apply to the 3D world only.", "光影只作用于 3D 世界。" ) );
            ImGui::Spacing();
            const std::string active_id = fp3d_shaderpacks::selected();
            ImGui::TextUnformatted( fp3d_ui::text( "Shader Pack", "光影包" ) );
            const auto active_pack = std::find_if( shader_entries.begin(), shader_entries.end(),
            [&]( const fp3d_shaderpacks::entry &pack ) {
                return pack.id == active_id;
            } );
            const float refresh_size = ImGui::GetFrameHeight();
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - refresh_size -
                                     ImGui::GetStyle().ItemSpacing.x );
            if( ImGui::BeginCombo( "##shaderpack", active_pack == shader_entries.end() ?
                                   active_id.c_str() : active_pack->title.c_str() ) ) {
                for( const auto &pack : shader_entries ) {
                    ImGui::PushID( pack.id.c_str() );
                    const bool selected = pack.id == active_id;
                    if( ImGui::Selectable( pack.title.c_str(), selected,
                                           pack.compatible ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled ) ) {
                        fp3d_shaderpacks::choose( pack.id );
                    }
                    ImGui::SetItemTooltip( "%s", pack.note.c_str() );
                    if( selected ) {
                        ImGui::SetItemDefaultFocus();
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            const bool refresh = ImGui::Button( "##refresh_shader_list", ImVec2( refresh_size, refresh_size ) );
            ImGui::SetItemTooltip( fp3d_ui::text( "Refresh Shader Packs", "刷新光影包列表" ) );
            const ImVec2 corner = ImGui::GetItemRectMin();
            const ImVec2 center( corner.x + refresh_size / 2, corner.y + refresh_size / 2 );
            const float radius = refresh_size * .23f;
            ImDrawList *draw = ImGui::GetWindowDrawList();
            const ImU32 gold = ImGui::GetColorU32( ImGuiCol_CheckMark );
            draw->PathArcTo( center, radius, .15f, 5.25f, 22 );
            draw->PathStroke( gold, ImDrawFlags_None, std::max( 1.f, refresh_size * .065f ) );
            const ImVec2 tip( center.x + radius * .68f, center.y - radius * .7f );
            draw->AddTriangleFilled( tip, ImVec2( tip.x - radius * .82f, tip.y ),
                                     ImVec2( tip.x, tip.y - radius * .82f ), gold );
            if( active_pack != shader_entries.end() ) {
                ImGui::TextWrapped( "%s", active_pack->note.c_str() );
            } else {
                ImGui::TextWrapped( fp3d_ui::text( "Current shader pack not found. Refresh the list or choose another pack.", "找不到当前光影包。刷新列表或选择其他光影包。" ) );
            }
            if( refresh ) {
                scan_shaders();
            }
            if( !scan_message.empty() ) {
                ImGui::TextWrapped( "%s", scan_message.c_str() );
            }
            const auto iris = fp3d_shaderpacks::selected_iris_pack();
            sync_iris_settings( iris );
            if( iris.source && iris.source->error.empty() ) {
                draw_iris_settings( *iris.source );
            }
            ImGui::Separator();
            if( ImGui::Button( fp3d_ui::text( "Open Shader Pack Folder", "打开光影包文件夹" ) ) ) {
                fp3d_shaderpacks::open_folder();
            }
            ImGui::SameLine();
            if( ImGui::Button( fp3d_ui::text( "Copy Path", "复制路径" ) ) ) {
                ImGui::SetClipboardText( fp3d_shaderpacks::directory().c_str() );
            }
            ImGui::SameLine();
            if( ImGui::Button( fp3d_ui::text( "Reload Current Shader Pack", "重载当前光影" ) ) ) {
                fp3d_shaderpacks::request_reload();
            }
            const auto status = fp3d_shaderpacks::status();
            if( !status.empty() && status != scan_message ) {
                ImGui::TextWrapped( "%s", status.c_str() );
            }
        }

        void draw_player_model_page() {
            static player_model_list catalog;
            catalog.poll();
            if( !catalog.scanned ) {
                catalog.refresh();
            }
            auto selection = get_option<std::string>( "FP3D_PLAYER_VRM" );
            auto source = model_source( selection );
            // Fall back to the per-format histories saved by earlier versions.
            constexpr const char *model_history[] = {
                "FP3D_PLAYER_LAST_3D", "FP3D_PLAYER_LAST_VRM", "FP3D_PLAYER_LAST_PMX"
            };
            const auto store_preferences = [&]() {
                player_model_message = get_options().save() ? "" : fp3d_ui::text( "Could not save player model settings.", "无法保存人物模型设置。" );
            };
            const auto choose = [&]( const std::string &id ) {
                if( selection != id ) {
                    player_preview_yaw = 0.f;
                    player_preview_zoom = 1.f;
                }
                const std::string &last_model = id.empty() ? selection : id;
                if( !last_model.empty() ) {
                    get_options().get_option( model_history[0] ).setValue( last_model );
                }
                get_options().get_option( "FP3D_PLAYER_VRM" ).setValue( id );
                selection = id;
                source = model_source( selection );
                store_preferences();
            };
            const auto &entries = catalog.result.entries;
            const char *sprite_label = fp3d_ui::text( "Classic Player Sprite", "原版人物贴图" );
            const char *model_label = fp3d_ui::text( "3D Player Model", "3D 玩家模型" );
            const float equal_width = ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) / 2.f;
            const float label_width = std::max( ImGui::CalcTextSize( sprite_label ).x,
                                               ImGui::CalcTextSize( model_label ).x );
            const bool single_row = equal_width >= label_width + 2 * ImGui::GetStyle().FramePadding.x;
            const float mode_width = single_row ? equal_width : -FLT_MIN;
            if( selection_button( sprite_label, source == player_model_source::tiles, ImVec2( mode_width, 0 ) ) &&
                source != player_model_source::tiles ) {
                choose( "" );
            }
            if( single_row ) {
                ImGui::SameLine();
            }
            auto candidate = entries.end();
            if( source == player_model_source::tiles ) {
                for( const char *key : model_history ) {
                    const auto history = entries.find( get_option<std::string>( key ) );
                    if( history != entries.end() && history->second.error.empty() ) {
                        candidate = history;
                        break;
                    }
                }
                if( candidate == entries.end() ) {
                    candidate = std::find_if( entries.begin(), entries.end(), []( const auto &item ) {
                        return item.second.error.empty();
                    } );
                }
            }
            ImGui::BeginDisabled( source == player_model_source::tiles && candidate == entries.end() );
            if( selection_button( model_label, source != player_model_source::tiles, ImVec2( mode_width, 0 ) ) &&
                candidate != entries.end() ) {
                choose( candidate->first );
            }
            ImGui::EndDisabled();

            ImGui::TextDisabled( "%s", fp3d_ui::text( "Supports .vrm and .pmx files", "支持 .vrm 和 .pmx 文件" ) );
            auto selected = entries.find( selection );
            const std::string shown = selected != entries.end() && !selected->second.name.empty() ?
                                      selected->second.name : selection.empty() ? fp3d_ui::text( "Select a Player Model", "请选择人物模型" ) : selection;
            ImGui::SetNextItemWidth( -FLT_MIN );
            if( ImGui::BeginCombo( "##vrm_model_list", shown.c_str() ) ) {
                for( const auto &[id, entry] : entries ) {
                    ImGui::PushID( id.c_str() );
                    const bool current = id == selection;
                    std::string label = model_source( id ) == player_model_source::mmd ? "[PMX] " : "[VRM] ";
                    label += entry.name.empty() || entry.name == id ? id : entry.name + "  (" + id + ")";
                    if( ImGui::Selectable( label.c_str(), current, entry.error.empty() ? 0 : ImGuiSelectableFlags_Disabled ) ) {
                        choose( id );
                    }
                    if( !entry.error.empty() && ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                        ImGui::SetTooltip( "%s", entry.error.c_str() );
                    }
                    if( current ) {
                        ImGui::SetItemDefaultFocus();
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::BeginDisabled( catalog.worker.valid() );
            if( ImGui::Button( fp3d_ui::text( "Refresh Model List", "刷新模型列表" ) ) ) {
                catalog.refresh();
                fp3d_compositor::reload_player_model();
                player_model_message.clear();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if( ImGui::Button( fp3d_ui::text( "Open Model Folder", "打开模型文件夹" ) ) ) {
                auto folder = fp3d_player_model::game_model_directory();
                player_model_failed_folder.reset();
                player_model_copy_result.reset();
                if( !open_model_folder( folder ) ) {
                    player_model_failed_folder = folder.make_preferred().u8string();
                }
            }
            if( player_model_failed_folder ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Could not open the model folder:", "无法打开模型文件夹：" ) );
                if( player_model_failed_folder->empty() ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "Could not locate the game directory.", "无法定位游戏目录。" ) );
                } else {
                    ImGui::TextWrapped( "%s", player_model_failed_folder->c_str() );
                }
                ImGui::BeginDisabled( player_model_failed_folder->empty() );
                if( ImGui::Button( fp3d_ui::text( "Copy Folder Path", "复制文件夹目录" ) ) ) {
                    player_model_copy_result = SDL_SetClipboardText( player_model_failed_folder->c_str() );
                }
                ImGui::EndDisabled();
                if( player_model_copy_result.has_value() ) {
                    ImGui::SameLine();
                    ImGui::TextWrapped( "%s", *player_model_copy_result ?
                                        fp3d_ui::text( "Path copied.", "已复制目录。" ) :
                                        fp3d_ui::text( "Could not copy the path.", "复制目录失败。" ) );
                }
            }
            if( catalog.worker.valid() ) {
                ImGui::TextDisabled( "%s", fp3d_ui::text( "Reading model catalog…", "正在读取模型目录…" ) );
            } else if( !catalog.result.error.empty() ) {
                ImGui::TextWrapped( "%s", catalog.result.error.c_str() );
            } else if( entries.empty() ) {
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Put .vrm or .pmx models in playermodels and refresh the list.", "将 .vrm 或 .pmx 模型放入 playermodels 后刷新列表。" ) );
            }
            selected = entries.find( selection );
            if( selected != entries.end() ) {
                const auto &entry = selected->second;
                if( !entry.error.empty() ) {
                    ImGui::TextWrapped( fp3d_ui::text( "Could not load model: %s", "模型读取失败：%s" ), entry.error.c_str() );
                } else if( entry.format == fp3d_vrm::format_version::pmx20 ||
                           entry.format == fp3d_vrm::format_version::pmx21 ) {
                    ImGui::TextDisabled( "%s", entry.format == fp3d_vrm::format_version::pmx21 ? "PMX 2.1" : "PMX 2.0" );
                } else {
                    ImGui::TextDisabled( "%s", entry.format == fp3d_vrm::format_version::vrm1 ? "VRM 1.0" : "VRM 0.x" );
                    if( !entry.humanoid || !entry.expressions || !entry.look_at || !entry.spring_bones ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Model is missing:%s%s%s%s.", "模型缺少%s%s%s%s。" ), entry.humanoid ? "" : fp3d_ui::text( " humanoid rig", " 人形骨骼" ),
                                           entry.expressions ? "" : fp3d_ui::text( " expressions", " 表情数据" ),
                                           entry.look_at ? "" : fp3d_ui::text( " gaze data", " 视线数据" ), entry.spring_bones ? "" : fp3d_ui::text( " spring bones", " 弹簧骨骼" ) );
                    }
                }
            }

            const float layout_width = ImGui::GetContentRegionAvail().x;
            const bool split = !selection.empty() && layout_width >= ImGui::GetFontSize() * 30.f &&
                               ImGui::BeginTable( "##vrm_preview_and_controls", 2, ImGuiTableFlags_SizingStretchProp );
            if( split ) {
                ImGui::TableSetupColumn( fp3d_ui::text( "Preview", "预览" ), ImGuiTableColumnFlags_WidthStretch, 1.1f );
                ImGui::TableSetupColumn( fp3d_ui::text( "Appearance", "外观" ), ImGuiTableColumnFlags_WidthStretch );
                ImGui::TableNextColumn();
            }
            const float preview_side = std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 16.f );
            std::optional<fp3d_player_model::model_features> features;
            if( !selection.empty() && preview_side > 0 ) {
                const char *const actions[] = { fp3d_ui::text( "Idle", "待机" ), fp3d_ui::text( "Walk", "走路" ), fp3d_ui::text( "Run", "跑步" ), fp3d_ui::text( "Crouch Idle", "蹲伏" ), fp3d_ui::text( "Crouch Walk", "蹲着走" ), fp3d_ui::text( "Death", "死亡" ) };
                static_assert( IM_ARRAYSIZE( actions ) == static_cast<int>( fp3d_player_model::player_action::count ) );
                ImGui::TextUnformatted( fp3d_ui::text( "Preview Animation", "预览动作" ) );
                const int per_row = preview_side >= ImGui::GetFontSize() * 14.f ? 3 : 2;
                for( int i = 0; i < IM_ARRAYSIZE( actions ); ++i ) {
                    if( i % per_row != 0 ) {
                        ImGui::SameLine();
                    }
                    if( ImGui::RadioButton( actions[i], &player_preview_action, i ) ) {
                        player_preview_activity = 0;
                    }
                }
                const char *const activities[] = {
                    fp3d_ui::text( "No Extra Animation", "无扩展动作" ), fp3d_ui::text( "Swim", "游泳" ), fp3d_ui::text( "Tread Water", "踩水" ), fp3d_ui::text( "Drive", "驾驶" ), fp3d_ui::text( "Sit", "坐姿" ), fp3d_ui::text( "Swing", "挥击" ), fp3d_ui::text( "Aim", "瞄准" ), fp3d_ui::text( "Fire", "射击" ), fp3d_ui::text( "Reload", "换弹" ), fp3d_ui::text( "Hit Reaction", "受击" ),
                    fp3d_ui::text( "Kneel", "跪下" ), fp3d_ui::text( "Kneeling Work", "跪地作业" ), fp3d_ui::text( "Rise from Kneeling", "从跪姿起身" ), fp3d_ui::text( "Talk", "交谈" ), fp3d_ui::text( "Pick Up from a High Surface", "高处拾取" ), fp3d_ui::text( "Open / Close Door", "开关门" ),
                    fp3d_ui::text( "Harvest", "收割" ), fp3d_ui::text( "Sow", "播种" ), fp3d_ui::text( "Water Plants", "浇水" ), fp3d_ui::text( "Chop Tree", "砍树" ), fp3d_ui::text( "Lie Down", "躺下" ), fp3d_ui::text( "Get Up", "起身" ), fp3d_ui::text( "Eat", "吃东西" ), fp3d_ui::text( "Drink", "喝水" ), fp3d_ui::text( "Think", "思考" ), fp3d_ui::text( "Rummage", "翻找" ),
                    fp3d_ui::text( "Standing Work", "站立作业" ), fp3d_ui::text( "Construction", "建造" ), fp3d_ui::text( "Sleep", "睡眠" ), fp3d_ui::text( "Light Exercise", "轻度健身" ), fp3d_ui::text( "Moderate Exercise", "中度健身" ), fp3d_ui::text( "Intense Exercise", "高强度健身" ), fp3d_ui::text( "Maximum-Intensity Exercise", "极限健身" ), fp3d_ui::text( "Listen", "倾听" ), fp3d_ui::text( "Pick Up from the Ground", "地面拾取" ), fp3d_ui::text( "Nod", "点头" ),
                    fp3d_ui::text( "Unarmed Attack", "空手攻击" ),
                    fp3d_ui::text( "Throw Item", "投掷" ),
                    fp3d_ui::text( "Put Down Low", "放到地面" ),
                    fp3d_ui::text( "Put Down High", "放到高处" ),
                    fp3d_ui::text( "Equip", "穿上装备" ),
                    fp3d_ui::text( "Unequip", "脱下装备" ),
                    fp3d_ui::text( "Wield", "拿出物品" ),
                    fp3d_ui::text( "Read", "阅读" ),
                    fp3d_ui::text( "Bandage", "包扎" ),
                    fp3d_ui::text( "Lockpick", "撬锁" ),
                    fp3d_ui::text( "Fish", "钓鱼" ),
                    fp3d_ui::text( "Start Fire", "生火" ),
                    fp3d_ui::text( "Wash", "清洗" ),
                    fp3d_ui::text( "Pry", "撞撬" ),
                    fp3d_ui::text( "Melee Stab", "刀剑刺击" ),
                    fp3d_ui::text( "Melee Blunt", "钝器砸击" ),
                    fp3d_ui::text( "Melee Thrust", "长柄前捅" ),
                    fp3d_ui::text( "Sidearm Idle", "手枪待机" ),
                    fp3d_ui::text( "Long Idle", "长枪待机" ),
                    fp3d_ui::text( "Long Fire", "长枪射击" ),
                    fp3d_ui::text( "Long Reload", "长枪换弹" ),
                    fp3d_ui::text( "Long Aim", "长枪瞄准" ),
                    fp3d_ui::text( "Bow Aim", "弓箭瞄准" ),
                    fp3d_ui::text( "Bow Release", "弓箭释放" ),
                    fp3d_ui::text( "Bow Ready", "弓箭准备" ),
                    fp3d_ui::text( "Bow Low", "弓箭低位" ),
                    fp3d_ui::text( "Crossbow Reload", "弩装填" )
                };
                static_assert( IM_ARRAYSIZE( activities ) == fp3d_player_model::activity_clips.size() + 1 );
                ImGui::SetNextItemWidth( preview_side );
                if( ImGui::Combo( "##vrm_activity_preview", &player_preview_activity,
                                  activities, IM_ARRAYSIZE( activities ), 10 ) &&
                    player_preview_activity > 0 &&
                    player_preview_action == static_cast<int>( fp3d_player_model::player_action::death ) ) {
                    player_preview_action = 0;
                }
                const auto activity = player_preview_activity > 0 ?
                                      std::optional<fp3d_player_model::activity_action>(
                                          static_cast<fp3d_player_model::activity_action>( player_preview_activity - 1 ) ) :
                                      std::nullopt;
                const float available_height = ImGui::GetContentRegionAvail().y -
                                               ImGui::GetFrameHeightWithSpacing() * 2.5f;
                const float image_side = std::min( preview_side,
                                        std::max( ImGui::GetFontSize() * 8.f, available_height ) );
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( preview_side - image_side ) * .5f );
                ImGui::InvisibleButton( "##vrm_preview", ImVec2( image_side, image_side ) );
                ImGui::SetItemKeyOwner( ImGuiKey_MouseWheelY );
                const auto &io = ImGui::GetIO();
                if( ImGui::IsItemActivated() ) {
                    player_preview_drag_yaw = player_preview_yaw;
                }
                if( ImGui::IsItemActive() || ImGui::IsItemDeactivated() ) {
                    const float dx = ImGui::GetMouseDragDelta( ImGuiMouseButton_Left, 0.f ).x;
                    player_preview_yaw = std::remainder( player_preview_drag_yaw + dx * .65f, 360.f );
                }
                if( ImGui::IsItemHovered() && io.MouseWheel != 0.f ) {
                    player_preview_zoom = std::clamp( player_preview_zoom * std::pow( 1.13f, io.MouseWheel ),
                                                      .65f, 1.85f );
                }
                if( ImGui::IsItemVisible() ) {
                    const auto preview = fp3d_compositor::player_model_preview( static_cast<int>( image_side ),
                                         static_cast<fp3d_player_model::player_action>( player_preview_action ),
                                         player_preview_yaw, player_preview_zoom, activity );
                    features = preview.features;
                    if( preview.image ) {
                        ImGui::GetWindowDrawList()->AddImage( reinterpret_cast<ImTextureID>( preview.image ),
                                ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
                        ImGui::SetItemTooltip( "%s", fp3d_ui::text( "Drag to rotate, scroll to zoom.", "拖动旋转，滚轮缩放" ) );
                    } else if( !preview.error.empty() ) {
                        ImGui::TextWrapped( fp3d_ui::text( "Could not load preview: %s", "预览加载失败：%s" ), preview.error.c_str() );
                    } else {
                        ImGui::TextDisabled( "%s", fp3d_ui::text( "Loading player model preview…", "正在加载人物预览…" ) );
                    }
                }
            }

            if( split ) {
                ImGui::TableNextColumn();
            }
            const bool pmx = source == player_model_source::mmd;
            const bool supports_physics = !features || features->secondary_motion;
            const struct {
                const char *key;
                const char *label;
                bool available;
            } preferences[] = {
                { "FP3D_PLAYER_VRM_BLINK", fp3d_ui::text( "Automatic Blinking", "自动眨眼" ), !features || features->blink },
                { "FP3D_PLAYER_VRM_GAZE", fp3d_ui::text( "Eye Tracking", "眼球跟随" ), !features || features->look_at },
                { "FP3D_PLAYER_VRM_SPRINGS", pmx ? fp3d_ui::text( "PMX Rigid and Soft Body Physics", "PMX 刚体及软体物理" ) :
                  fp3d_ui::text( "VRM Spring Bone Physics", "VRM 弹簧骨骼物理" ), supports_physics },
                { "FP3D_PLAYER_VRM_OUTLINE", pmx ? fp3d_ui::text( "PMX Material Outlines", "PMX 材质描边" ) :
                  fp3d_ui::text( "MToon Material Outlines", "MToon 材质描边" ), true },
                { "FP3D_PLAYER_WIND", fp3d_ui::text( "Wind Response", "风速联动" ), supports_physics }
            };
            if( source != player_model_source::tiles ) {
                int scale = get_option<int>( "FP3D_PLAYER_VRM_SCALE" );
                ImGui::TextUnformatted( fp3d_ui::text( "Model Scale", "模型大小" ) );
                ImGui::SetNextItemWidth( std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 16.f ) );
                if( ImGui::SliderInt( "##vrm_scale", &scale, 50, 150, "%d%%" ) ) {
                    get_options().get_option( "FP3D_PLAYER_VRM_SCALE" ).setValue( std::to_string( scale ) );
                }
                if( ImGui::IsItemDeactivatedAfterEdit() ) {
                    store_preferences();
                }
                for( const auto &preference : preferences ) {
                    bool enabled = get_option<bool>( preference.key );
                    ImGui::BeginDisabled( !preference.available );
                    if( ImGui::Checkbox( preference.label, &enabled ) ) {
                        get_options().get_option( preference.key ).setValue( enabled ? "true" : "false" );
                        store_preferences();
                    }
                    ImGui::EndDisabled();
                }
                int physics_quality = get_option<int>( "FP3D_PLAYER_PHYSICS_QUALITY" );
                const char *quality_labels[] = { fp3d_ui::text( "Off", "关闭" ), fp3d_ui::text( "Low", "低" ), fp3d_ui::text( "Medium", "中" ), fp3d_ui::text( "High", "高" ) };
                ImGui::BeginDisabled( !supports_physics );
                ImGui::SetNextItemWidth( std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 10.f ) );
                if( ImGui::Combo( fp3d_ui::text( "Physics Quality", "物理质量" ), &physics_quality, quality_labels, IM_ARRAYSIZE( quality_labels ) ) ) {
                    get_options().get_option( "FP3D_PLAYER_PHYSICS_QUALITY" ).setValue( std::to_string( physics_quality ) );
                    store_preferences();
                }
                ImGui::EndDisabled();
            }
            if( features && ( !features->humanoid || !features->blink || !features->look_at ||
                              !features->secondary_motion ) ) {
                ImGui::TextWrapped( fp3d_ui::text( "This model is missing:%s%s%s%s.", "此模型缺少%s%s%s%s。" ), features->humanoid ? "" : fp3d_ui::text( " a basic humanoid rig", " 基础人形骨骼" ),
                                    features->blink ? "" : fp3d_ui::text( " blink expressions", " 眨眼表情" ), features->look_at ? "" : fp3d_ui::text( " gaze controls", " 视线控制" ),
                                    features->secondary_motion ? "" : fp3d_ui::text( " physics structures", " 可用物理结构" ) );
            }
            if( split ) {
                ImGui::EndTable();
            }
            if( ImGui::CollapsingHeader( fp3d_ui::text( "Cache Management", "缓存管理" ) ) ) {
                auto &panel = cache_panel();
                panel.poll();
                const auto cache = fp3d_vrm::game_cache_directory();
                bool enabled = get_option<bool>( "FP3D_PLAYER_DISK_CACHE" );
                if( ImGui::Checkbox( fp3d_ui::text( "Enable Player Model Disk Cache", "启用人物磁盘缓存" ), &enabled ) ) {
                    get_options().get_option( "FP3D_PLAYER_DISK_CACHE" ).setValue( enabled ? "true" : "false" );
                    store_preferences();
                }
                int capacity = get_option<int>( "FP3D_PLAYER_CACHE_LIMIT" );
                ImGui::SetNextItemWidth( std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 9.f ) );
                if( ImGui::InputInt( fp3d_ui::text( "Size Limit (MiB)", "容量上限 (MiB)" ), &capacity, 256 ) ) {
                    get_options().get_option( "FP3D_PLAYER_CACHE_LIMIT" ).setValue(
                        std::to_string( std::clamp( capacity, 256, 8192 ) ) );
                }
                if( ImGui::IsItemDeactivatedAfterEdit() ) {
                    store_preferences();
                    panel.start( player_cache_action::trim );
                }
                const char *const labels[] = {
                    fp3d_ui::text( "Catalog Index", "目录索引" ), fp3d_ui::text( "Models", "模型" ), fp3d_ui::text( "Textures", "贴图" ), fp3d_ui::text( "Base Animation Retargeting", "基础动作映射" ), fp3d_ui::text( "Extra Animation Retargeting", "扩展动作映射" ), "VMD", fp3d_ui::text( "Thumbnails", "缩略图" )
                };
                static_assert( std::size( labels ) == fp3d_vrm::cache_categories.size() );
                ImGui::Text( fp3d_ui::text( "Usage %.1f MiB / %d MiB", "占用 %.1f MiB / %d MiB" ), static_cast<double>( panel.usage.bytes ) /
                             fp3d_vrm::cache_mib, get_option<int>( "FP3D_PLAYER_CACHE_LIMIT" ) );
                if( ImGui::TreeNode( fp3d_ui::text( "Usage by Category", "分类占用" ) ) ) {
                    for( std::size_t i = 0; i < std::size( labels ); ++i ) {
                        ImGui::Text( "%s  %.2f MiB", labels[i], static_cast<double>( panel.usage.categories[i] ) /
                                     fp3d_vrm::cache_mib );
                    }
                    ImGui::TreePop();
                }
                ImGui::BeginDisabled( panel.worker.valid() );
                if( ImGui::Button( fp3d_ui::text( "Clear Player Model Disk Cache", "清理人物磁盘缓存" ) ) ) {
                    panel.start( player_cache_action::clear );
                }
                ImGui::EndDisabled();
                ImGui::BeginDisabled( panel.worker.valid() || !enabled || selection.empty() );
                if( ImGui::Button( fp3d_ui::text( "Rebuild Selected Model Cache", "重建所选人物缓存" ) ) ) {
                    panel.start( player_cache_action::rebuild );
                }
                ImGui::EndDisabled();
                std::error_code error;
                const bool present = std::filesystem::is_directory( cache, error );
                ImGui::BeginDisabled( !present );
                if( ImGui::Button( fp3d_ui::text( "Open Player Model Cache Folder", "打开人物缓存文件夹" ) ) && !open_model_folder( cache ) ) {
                    player_model_message = fp3d_ui::text( "Could not open the player model cache folder.", "无法打开人物缓存文件夹。" );
                }
                ImGui::EndDisabled();
                if( !panel.status.empty() ) {
                    ImGui::TextWrapped( "%s", panel.status.c_str() );
                }
                if( std::chrono::steady_clock::now() - panel.inspected > std::chrono::seconds( 5 ) ) {
                    panel.start( player_cache_action::inspect );
                }
            }
            if( ImGui::Button( fp3d_ui::text( "Reset Player Model Defaults", "恢复人物模型默认设置" ) ) ) {
                auto &player_model = get_options().get_option( "FP3D_PLAYER_VRM" );
                player_model.setValue( player_model.getDefaultValue() );
                for( const char *key : model_history ) {
                    get_options().get_option( key ).setValue( "" );
                }
                get_options().get_option( "FP3D_PLAYER_VRM_SCALE" ).setValue( "100" );
                auto &physics = get_options().get_option( "FP3D_PLAYER_PHYSICS_QUALITY" );
                physics.setValue( physics.getDefaultValue() );
                for( const auto &preference : preferences ) {
                    auto &option = get_options().get_option( preference.key );
                    option.setValue( option.getDefaultValue() );
                }
                player_preview_action = 0;
                player_preview_activity = 0;
                player_preview_yaw = 0.f;
                player_preview_zoom = 1.f;
                store_preferences();
            }
            if( !player_model_message.empty() ) {
                ImGui::TextWrapped( "%s", player_model_message.c_str() );
            }
        }

        void close_hud_layout() {
            hud_layout_draft.reset();
            size_panel.reset();
            selected_panel.reset();
            dragging_panel.reset();
            place_selected_panel = false;
            hud_layout_save_failed = false;
            focus_window = true;
        }

        void draw_hud_layout() {
            using namespace fp3d_hud_layout;
            const auto *viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos( viewport->Pos );
            ImGui::SetNextWindowSize( viewport->Size );
            ImGui::PushStyleColor( ImGuiCol_WindowBg, ImVec4( 1.f, 1.f, 1.f, 1.f ) );
            ImGui::PushStyleColor( ImGuiCol_PopupBg, ImVec4( .96f, .97f, .99f, 1.f ) );
            ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( .12f, .14f, .17f, 1.f ) );
            ImGui::PushStyleColor( ImGuiCol_Button, ImVec4( .79f, .86f, .93f, 1.f ) );
            ImGui::PushStyleColor( ImGuiCol_FrameBg, ImVec4( .82f, .87f, .92f, 1.f ) );
            if( ImGui::Begin( "##modern_hud_position_editor", nullptr,
                              ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                              ImGuiWindowFlags_NoSavedSettings ) ) {
                ImGui::TextUnformatted( fp3d_ui::text( "Edit UI Positions", "编辑 UI 位置" ) );
                ImGui::SameLine();
                if( ImGui::Button( fp3d_ui::text( "Save", "保存" ) ) ) {
                    if( fp3d_hud_layout::save( *hud_layout_draft ) ) {
                        close_hud_layout();
                        ui_manager::invalidate_all_ui_adaptors();
                    } else {
                        hud_layout_save_failed = true;
                    }
                }
                ImGui::SameLine();
                if( ImGui::Button( fp3d_ui::text( "Restore Defaults", "恢复默认位置" ) ) &&
                    hud_layout_draft ) {
                    hud_layout_draft->positions = {};
                    selected_panel.reset();
                    dragging_panel.reset();
                    place_selected_panel = false;
                }
                ImGui::SameLine();
                if( ImGui::Button( fp3d_ui::text( "Cancel", "取消" ) ) && hud_layout_draft ) {
                    close_hud_layout();
                }
                if( hud_layout_draft ) {
                    if( hud_layout_save_failed ) {
                        ImGui::TextUnformatted( fp3d_ui::text( "Could not save UI positions.",
                                                              "无法保存 UI 位置。" ) );
                    }
                    ImGui::SetNextItemWidth( 180.f );
                    if( ImGui::BeginCombo( "##choose_hud_panel", selected_panel ? fp3d_hud_layout::label( *selected_panel ) :
                                           fp3d_ui::text( "Choose a panel", "选择面板" ) ) ) {
                        for( int i = 0; i < panel_count; ++i ) {
                            const auto id = static_cast<panel>( i );
                            if( ImGui::Selectable( fp3d_hud_layout::label( id ), selected_panel == id ) ) {
                                selected_panel = id;
                                place_selected_panel = movable( id );
                                dragging_panel.reset();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::SameLine();
                    if( selected_panel == panel::player_marker ) {
                        ImGui::Checkbox( fp3d_ui::text( "Show##marker", "显示##marker" ),
                                         &hud_layout_draft->show_player_markers );
                        ImGui::SameLine();
                    }
                    ImGui::TextWrapped( "%s", selected_panel == panel::player_marker ?
                                        fp3d_ui::text( "Tracks player direction. Right-click to resize.",
                                                "自动跟随玩家方位，右键调整大小。" ) : place_selected_panel ?
                                        fp3d_ui::text( "Click the canvas to move the selected panel.",
                                                "在画布上点击，移动选中的面板。" ) :
                                        fp3d_ui::text( "Drag to move; right-click to resize. Save to apply.",
                                                "拖动移动，右键调整大小，保存后生效。" ) );
                    const auto canvas = render_preview( *hud_layout_draft );
                    if( canvas.texture ) {
                        const ImVec2 available = ImGui::GetContentRegionAvail();
                        const float scale = std::min( available.x / canvas.area.w, available.y / canvas.area.h );
                        if( scale > 0.f ) {
                            ImGui::SetCursorPosX( ImGui::GetCursorPosX() +
                                                 ( available.x - canvas.area.w * scale ) / 2.f );
                            const ImVec2 origin = ImGui::GetCursorScreenPos();
                            ImGui::Image( ( ImTextureID )( intptr_t )canvas.texture,
                                          ImVec2( canvas.area.w * scale, canvas.area.h * scale ) );
                            const ImVec2 cursor = ImGui::GetMousePos();
                            const int x = static_cast<int>( ( cursor.x - origin.x ) / scale );
                            const int y = static_cast<int>( ( cursor.y - origin.y ) / scale );
                            if( ImGui::IsItemHovered() && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                                for( auto it = canvas.widgets.rbegin(); it != canvas.widgets.rend(); ++it ) {
                                    if( place_selected_panel ? selected_panel == it->id :
                                        it->bounds.contains( x, y ) ) {
                                        if( !movable( it->id ) ) {
                                            selected_panel = it->id;
                                            dragging_panel.reset();
                                            place_selected_panel = false;
                                            break;
                                        }
                                        dragging_panel = *it;
                                        selected_panel = it->id;
                                        drag_offset = place_selected_panel ?
                                                      ImVec2( it->bounds.w / 2.f, it->bounds.h / 2.f ) :
                                                      ImVec2( x - it->bounds.x, y - it->bounds.y );
                                        if( place_selected_panel ) {
                                            hud_layout_draft->move( it->id, it->bounds, canvas.area,
                                                                    x - drag_offset.x, y - drag_offset.y );
                                        }
                                        place_selected_panel = false;
                                        break;
                                    }
                                }
                            }
                            if( ImGui::IsItemHovered() && ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) {
                                if( const auto *widget = widget_at( canvas, x, y ) ) {
                                    size_panel = selected_panel = widget->id;
                                    dragging_panel.reset();
                                    place_selected_panel = false;
                                    ImGui::OpenPopup( "##hud_component_size" );
                                }
                            }
                            if( dragging_panel && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
                                hud_layout_draft->move( dragging_panel->id, dragging_panel->bounds, canvas.area,
                                                        x - drag_offset.x, y - drag_offset.y );
                            }
                            if( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
                                dragging_panel.reset();
                            }
                            for( const auto &widget : canvas.widgets ) {
                                if( selected_panel == widget.id ) {
                                    const auto &box = widget.bounds;
                                    ImGui::GetWindowDrawList()->AddRect(
                                        ImVec2( origin.x + box.x * scale, origin.y + box.y * scale ),
                                        ImVec2( origin.x + ( box.x + box.w ) * scale,
                                                origin.y + ( box.y + box.h ) * scale ),
                                        IM_COL32( 24, 133, 255, 255 ), 0.f, 0, 2.f );
                                }
                            }
                        }
                        if( size_panel && ImGui::BeginPopup( "##hud_component_size" ) ) {
                            const panel id = *size_panel;
                            ImGui::Text( "%s: %s", fp3d_hud_layout::label( id ), fp3d_ui::text( "Size", "大小" ) );
                            ImGui::Separator();
                            if( id == panel::player_marker ) {
                                ImGui::Checkbox( fp3d_ui::text( "Show", "显示" ), &hud_layout_draft->show_player_markers );
                            }
                            const int current = hud_layout_draft->scale( id );
                            for( int size = 25; size <= 200; size += 25 ) {
                                const std::string name = std::to_string( size ) + "%";
                                if( ImGui::Selectable( name.c_str(), current == size ) ) {
                                    hud_layout_draft->set_scale( id, size );
                                }
                                if( current == size ) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndPopup();
                        }
                    } else {
                        ImGui::TextUnformatted( fp3d_ui::text( "Preview could not be rendered.",
                                                              "无法绘制预览。" ) );
                    }
                }
            }
            ImGui::End();
            ImGui::PopStyleColor( 5 );
        }

        void draw_hud_page() {
            if( ImGui::Button( fp3d_ui::text( "Edit UI Positions", "编辑 UI 位置" ), ImVec2( -1, 0 ) ) ) {
                hud_layout_draft = fp3d_hud_layout::saved();
            }
            const auto transparency_slider = [this]( const char *id, const char *key, int low, int high ) {
                int value = get_option<int>( key );
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::SliderInt( id, &value, low, high, "%d%%",
                                      ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp ) ) {
                    get_options().get_option( key ).setValue( std::to_string( value ) );
                    slider_save_pending = true;
                }
            };
            ImGui::TextUnformatted( fp3d_ui::text( "HUD Transparency", "HUD 透明度" ) );
            transparency_slider( "##hud_transparency", fp3d_hud_transparency::option,
                                 fp3d_hud_transparency::minimum, fp3d_hud_transparency::maximum );
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Adjust the backgrounds of the status, log, hotbar and other HUD panels. 0% is opaque. Defaults to 20% and saves automatically.", "调整状态栏、日志、快捷栏等 HUD 面板的背景。0% 为不透明，默认 20%，松开后自动保存。" ) );
            ImGui::TextUnformatted( fp3d_ui::text( "Survival Menu Background Transparency", "生存菜单背景透明度" ) );
            transparency_slider( "##survival_menu_transparency", fp3d_survival_transparency::option,
                                 fp3d_survival_transparency::minimum, fp3d_survival_transparency::maximum );
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Tab Survival Menu and Quick Pickup share this setting. 0% is opaque. Changes save automatically.", "Tab 生存菜单和简易拾取共用此设置。0% 为不透明，拖动后自动保存。" ) );
            if( draw_option_checkbox( fp3d_ui::text( "Expand containers by default when picking up items", "拾取时默认展开容器" ),
                                      fp3d_pickup_preferences::option ) ) {
                get_options().save();
            }
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Applies to Quick Pickup and nearby items in the survival menu. Manual choices take priority.", "适用于简易拾取和生存菜单的附近物品。已手动展开或收起的容器保持原状态。" ) );
            ImGui::Separator();
            ImGui::TextUnformatted( fp3d_ui::text( "Modern UI Scale", "现代 UI 大小" ) );
            ImGui::TextWrapped( "%s", fp3d_ui::text( "Scale each panel, including text and icons, from 25% to 200% in 25% steps. Settings are saved automatically.", "各面板独立缩放（含文字和图标），每档 25%，范围 25%～200%。修改自动保存，重新打开游戏后仍然生效。" ) );
            ImGui::Separator();
            {
                using namespace fp3d_hud_layout;
                auto draft = fp3d_hud_layout::saved();
                int step = draft.scale( panel::player_marker ) / 25;
                const std::string format = std::to_string( step * 25 ) + "%%";
                ImGui::TextUnformatted( fp3d_hud_layout::label( panel::player_marker ) );
                ImGui::SameLine();
                const bool changed = ImGui::Checkbox( fp3d_ui::text( "Show##markers", "显示##markers" ),
                                                      &draft.show_player_markers );
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::SliderInt( "##marker_scale", &step, 1, 8, format.c_str(),
                                      ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp ) || changed ) {
                    draft.set_scale( panel::player_marker, step * 25 );
                    fp3d_hud_layout::save( draft );
                }
            }
            for( const auto &panel : fp3d_hud::panel_settings ) {
                ImGui::PushID( panel.option );
                const auto id = fp3d_hud_layout::panel_for_scale_option( panel.option );
                const auto &saved_layout = fp3d_hud_layout::saved();
                int step = ( id ? saved_layout.scale( *id ) : get_option<int>( panel.option ) ) / 25;
                const std::string format = std::to_string( step * 25 ) + "%%";
                ImGui::TextUnformatted( panel.localized_label() );
                ImGui::SameLine();
                bool visible = get_option<bool>( panel.visibility_option );
                if( ImGui::Checkbox( fp3d_ui::text( "Show##hud_visible", "显示##hud_visible" ), &visible ) ) {
                    get_options().get_option( panel.visibility_option ).setValue( visible ? "true" : "false" );
                    get_options().save();
                }
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::SliderInt( "##hud_size", &step, 1, 8, format.c_str(),
                                     ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp ) ) {
                    if( id && saved_layout.sizes[static_cast<int>( *id )] ) {
                        auto draft = saved_layout;
                        draft.set_scale( *id, step * 25 );
                        fp3d_hud_layout::save( draft );
                    } else {
                        get_options().get_option( panel.option ).setValue( std::to_string( step * 25 ) );
                        slider_save_pending = true;
                    }
                }
                ImGui::PopID();
            }
            if( ImGui::Button( fp3d_ui::text( "Reset Scale", "恢复默认大小" ) ) ) {
                auto draft = fp3d_hud_layout::saved();
                if( draft.sizes != decltype( draft.sizes ){} ) {
                    draft.sizes = {};
                    fp3d_hud_layout::save( draft );
                }
                for( const auto &panel : fp3d_hud::panel_settings ) {
                    auto &option = get_options().get_option( panel.option );
                    option.setValue( option.getDefaultValue() );
                }
                get_options().save();
            }
            ImGui::SameLine();
            if( ImGui::Button( fp3d_ui::text( "Reset Visibility", "恢复默认显示" ) ) ) {
                auto draft = fp3d_hud_layout::saved();
                if( !draft.show_player_markers ) {
                    draft.show_player_markers = true;
                    fp3d_hud_layout::save( draft );
                }
                for( const auto &panel : fp3d_hud::panel_settings ) {
                    auto &option = get_options().get_option( panel.visibility_option );
                    option.setValue( option.getDefaultValue() );
                }
                get_options().save();
            }
        }

        bool selection_button( const char *label, bool selected, const ImVec2 &size ) {
            if( selected ) {
                const ImVec4 amber = ImGui::GetStyleColorVec4( ImGuiCol_CheckMark );
                ImGui::PushStyleColor( ImGuiCol_Border, amber );
                ImGui::PushStyleColor( ImGuiCol_Text, amber );
                ImGui::PushStyleColor( ImGuiCol_Button, ImGui::GetStyleColorVec4( ImGuiCol_Header ) );
            }
            const bool pressed = ImGui::Button( label, size );
            if( selected ) {
                ImGui::PopStyleColor( 3 );
            }
            return pressed;
        }

        void draw_mode_choice( int field, const char *title, const char *classic,
                               const char *modern, int &value ) {
            ImGui::PushID( field );
            ImGui::TextUnformatted( title );
            const float width = ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) / 2;
            const ImVec2 size( width, ImGui::GetFrameHeight() * 1.2f );
            if( selection_button( classic, value == 0, size ) ) {
                value = 0;
                use_defaults[field] = false;
            }
            ImGui::SameLine();
            if( selection_button( modern, value == 1, size ) ) {
                value = 1;
                use_defaults[field] = false;
            }
            ImGui::Spacing();
            ImGui::PopID();
        }

        void draw_game_page() {
            const auto &background = get_options().get_option( fp3d_menu::background_option );
            if( draw_option_checkbox( background.getMenuText().c_str(), fp3d_menu::background_option ) ) {
                get_options().save();
                if( is_main_menu_demo_active() ) {
                    // Apply both directions immediately, only on the title screen.
                    start_native_menu_demo();
                }
            }
            ImGui::TextWrapped( "%s", background.getTooltip().c_str() );
            ImGui::Separator();
            fp3d_simple_ui::accent_text( fp3d_ui::text( "2D Pixel Effects", "2D 像素效果" ) );
            bool changed = false;
            for( const char *id : { "FP3D_2D_WEATHER", "FP3D_2D_LIGHTNING",
                                    "FP3D_2D_WATER", "FP3D_2D_LIGHTING", "FP3D_2D_TIME_TINT",
                                    "FP3D_2D_DEBRIS", "FP3D_2D_DOOR_SHAKE" } ) {
                const auto &opt = get_options().get_option( id );
                changed |= draw_option_checkbox( opt.getMenuText().c_str(), id );
                ImGui::TextWrapped( "%s", opt.getTooltip().c_str() );
            }
            if( changed ) {
                get_options().save();
            }
            ImGui::Separator();
            fp3d_simple_ui::accent_text( fp3d_ui::text( "Other Game Settings", "其他游戏设置" ) );
            const auto *room = fp3d_multiplayer::peer_view::presented;
            if( room ? std::any_of( room->room_mods.begin(), room->room_mods.end(),
            []( const mod_id &id ) { return id.str() == "magiclysm"; } ) :
                !world_generator || !world_generator->active_world || fp3d_modern_ui::magiclysm_enabled() ) {
                const auto &spell_fx = get_options().get_option( "FP3D_SPELL_EFFECTS" );
                if( draw_option_checkbox( spell_fx.getMenuText().c_str(), "FP3D_SPELL_EFFECTS" ) ) {
                    get_options().save();
                }
                ImGui::TextWrapped( "%s", spell_fx.getTooltip().c_str() );
                ImGui::Separator();
            }
            constexpr const char *vision_option = "REALTIME_DIRECTIONAL_VISION";
            bool directional_vision = get_option<bool>( vision_option );
            if( ImGui::Checkbox( fp3d_ui::text( "Realtime Directional Vision", "实时模式方向性视野" ),
                                 &directional_vision ) ) {
                get_options().get_option( vision_option ).setValue(
                    std::string( directional_vision ? "true" : "false" ) );
                get_options().save();
            }
            ImGui::TextWrapped( fp3d_ui::text(
                                    "Face the direction you move or aim in 2D and overhead. First and third person follow the camera.",
                                    "在 2D 和俯视角中，视野朝向跟随移动或瞄准方向。第一、第三人称跟随镜头。" ) );
            ImGui::Separator();

            constexpr const char *walk_option = "FP3D_SPRITE_WALK_ANIMATION";
            bool sprite_walk = get_option<bool>( walk_option );
            if( ImGui::Checkbox( fp3d_ui::text( "Player and NPC Walking Animation", "玩家与 NPC 行走动画" ),
                                 &sprite_walk ) ) {
                get_options().get_option( walk_option ).setValue( std::string( sprite_walk ? "true" : "false" ) );
                get_options().save();
            }
            ImGui::TextWrapped( fp3d_ui::text( "Smooth steps and a slight sway for player and NPC sprites. Does not change turns or 3D character model animations.",
                                              "贴图玩家和 NPC 移动时会平滑迈步、轻微摆动；回合和 3D 骨骼模型动画保持原样。" ) );
            ImGui::Separator();

            constexpr const char *creature_option = "FP3D_CREATURE_ANIMATION";
            bool animate_creatures = get_option<bool>( creature_option );
            if( ImGui::Checkbox( fp3d_ui::text( "Creature Animation", "生物动画" ), &animate_creatures ) ) {
                get_options().get_option( creature_option ).setValue(
                    std::string( animate_creatures ? "true" : "false" ) );
                get_options().save();
            }
            ImGui::TextWrapped( fp3d_ui::text( "Animate moving creatures in 2D and 3D with UndeadPeople, UltiCa, AltiCa or Chibi_Ultica. Skips NPCs, fallback sprites and unsupported artwork.",
                                              "在 2D 和 3D 中为移动的生物播放动画。支持不死人（UndeadPeople）、UltiCa、AltiCa 和 Chibi_Ultica。跳过 NPC、缺图替代和未适配的外观。" ) );
            ImGui::Separator();

            constexpr const char *attack_option = "FP3D_CREATURE_ATTACK_ANIMATION";
            bool attacks = get_option<bool>( attack_option );
            if( ImGui::Checkbox( fp3d_ui::text( "Creature Attack Animation", "生物攻击动画" ), &attacks ) ) {
                get_options().get_option( attack_option ).setValue( std::string( attacks ? "true" : "false" ) );
                get_options().save();
            }
            ImGui::TextWrapped( fp3d_ui::text(
                                    "Animate melee attacks and special abilities in realtime for UndeadPeople, UltiCa, AltiCa and ChibiUltica in 2D and 3D. Missing sprites keep their symbols and show skill effects. Independent of walking animations.",
                                    "实时制 2D 和 3D 下，不死人（UDP）、UltiCa、AltiCa 和 ChibiUltica 的生物会随攻击进度播放近战和特殊技能动画。缺图时保留原字符并显示技能特效。可独立于行走动画开启。" ) );
            ImGui::Separator();

            constexpr const char *fall_option = "FP3D_MONSTER_FALL";
            bool falls = get_option<bool>( fall_option );
            if( ImGui::Checkbox( fp3d_ui::text( "Monster Knockdown Animation", "怪物倒地动画" ), &falls ) ) {
                get_options().get_option( fall_option ).setValue( std::string( falls ? "true" : "false" ) );
                get_options().save();
            }
            ImGui::TextWrapped( fp3d_ui::text(
                                    "UndeadPeople, UltiCa, ChibiUltica and AltiCa in realtime 2D and 3D. Follows knockdown duration independently of walking animations.",
                                    "实时制 2D 和 3D 使用 UDP、UltiCa、ChibiUltica 或 AltiCa 贴图时，按倒地时间播放摔倒、伏地和挣扎起身。可单独开启。" ) );
            ImGui::Separator();

            const auto life_option = []( const char *id, const char *label, const char *hint ) {
                bool enabled = get_option<bool>( id );
                if( ImGui::Checkbox( label, &enabled ) ) {
                    get_options().get_option( id ).setValue( std::string( enabled ? "true" : "false" ) );
                    get_options().save();
                }
                ImGui::TextWrapped( "%s", hint );
                ImGui::Separator();
            };
            life_option( "FP3D_MONSTER_DEATH", fp3d_ui::text( "Creature Death Animation", "生物死亡动画" ),
                         fp3d_ui::text( "Show creatures collapsing on death in realtime. Excludes players and NPCs.",
                                        "实时制下，生物死亡时倒下并衔接尸体或残骸。玩家和 NPC 不受影响。" ) );
            life_option( "FP3D_CORPSE_REVIVAL", fp3d_ui::text( "Corpse Revival Animation", "尸体复活动画" ),
                         fp3d_ui::text( "Play the rise independently of knockdown animations. Both options support UDP, UltiCa, ChibiUltica and AltiCa.",
                                        "按复活后的倒地时间播放抽动、撑地与起身。两个选项均支持 UDP、UltiCa、ChibiUltica、AltiCa，可独立开启。" ) );

            life_option( "FP3D_MONSTER_EVOLUTION", fp3d_ui::text( "Creature Evolution Animation", "生物进化动画" ),
                         fp3d_ui::text( "Animate witnessed evolution when both sprites exist in UDP, UltiCa, ChibiUltica or AltiCa.",
                                        "仅播放眼前发生的进化。支持 UDP、UltiCa、ChibiUltica、AltiCa，缺少任一原贴图时直接切换。" ) );

            constexpr const char *option = "FP3D_THIRD_PERSON_AVATAR_FADE";
            bool avatar_fade = get_option<bool>( option );
            if( ImGui::Checkbox( fp3d_ui::text( "Fade Player Near the Third-Person Camera", "第三人称镜头靠近时人物虚化" ), &avatar_fade ) ) {
                get_options().get_option( option ).setValue( std::string( avatar_fade ? "true" : "false" ) );
                get_options().save();
            }
            ImGui::TextWrapped( fp3d_ui::text( "When off, the player model stays unchanged as the third-person camera approaches. First-person and top-down views are unaffected.", "关闭后，第三人称镜头贴近时保持人物模型原样。第一人称和俯视角不受影响。" ) );
        }

        void draw_view_page() {
            draw_mode_choice( 0, fp3d_ui::text( "Rendering Mode", "渲染模式" ), "2D", "3D", view );
            if( use_defaults[1] && get_options().get_option( mode_options[1] ).getDefaultValue() == "auto" ) {
                keys = fp3d_compositor::default_modern_controls( view != 0 );
            }
            if( use_defaults[2] && get_options().get_option( mode_options[2] ).getDefaultValue() == "auto" ) {
                style = view;
            }
            draw_mode_choice( 1, fp3d_ui::text( "Keybinding Mode", "键位模式" ), fp3d_ui::text( "Classic Controls", "经典键位" ), fp3d_ui::text( "Modern Controls", "现代键位" ), keys );
            draw_mode_choice( 2, fp3d_ui::text( "UI Mode", "UI 模式" ), fp3d_ui::text( "Classic UI", "经典 UI" ), fp3d_ui::text( "Modern UI", "现代 UI" ), style );
            if( view ) {
                ImGui::Separator();
                fp3d_simple_ui::accent_text( fp3d_ui::text( "3D Settings", "3D 专属设置" ) );
                ImGui::TextUnformatted( fp3d_ui::text( "Camera View", "视角" ) );
                ImGui::SetNextItemWidth( -1 );
                ImGui::Combo( "##camera", &camera_mode, fp3d_ui::text( "First Person\0Top-Down\0Third Person\0", "第一人称\0上帝视角\0第三人称\0" ) );
                ImGui::TextWrapped( fp3d_ui::text( "F6 cycles first-person, top-down, and third-person views. In third-person, move the mouse to look and scroll to change the camera distance.", "F6 循环切换第一人称、上帝视角、第三人称；第三人称用鼠标转向，滚轮调整镜头距离。" ) );
                ImGui::Spacing();
                fp3d_simple_ui::accent_text( fp3d_ui::text( "Character and Monster Scale", "角色与怪物大小" ) );
                ImGui::TextWrapped( "%s", fp3d_ui::text( "Scale 3D monster and NPC sprites independently from 50% to 130% (default 80%). This doesn't change their position, collisions, attack or interaction range, or 2D scale. Changes save automatically.", "3D 视角中怪物与 NPC 贴图的显示比例，50%～130%，默认 80%。以脚底为缩放锚点；地图坐标、碰撞体积、攻击与交互范围、2D 视角比例均不变。两者可分别调整，修改自动保存。" ) );
                struct actor_scale_setting {
                    const char *option;
                    const char *label;
                };
                const std::array<actor_scale_setting, 2> actor_scales = {{
                        { "FP3D_MONSTER_SCALE", fp3d_ui::text( "Monster Scale", "怪物大小" ) },
                        { "FP3D_NPC_SCALE", fp3d_ui::text( "NPC Scale", "NPC 大小" ) }
                    }};
                for( const auto &setting : actor_scales ) {
                    ImGui::PushID( setting.option );
                    int percent = get_option<int>( setting.option );
                    ImGui::TextUnformatted( setting.label );
                    ImGui::SetNextItemWidth( -1 );
                    if( ImGui::SliderInt( "##actor_scale", &percent, 50, 130, "%d%%",
                                          ImGuiSliderFlags_AlwaysClamp ) ) {
                        get_options().get_option( setting.option ).setValue( std::to_string( percent ) );
                        slider_save_pending = true;
                    }
                    ImGui::PopID();
                }
            }
        }

        bool draw_distant_terrain_options() {
            bool landscape = get_option<bool>( "FP3D_LANDSCAPE" );
            auto &enabled = get_options().get_option( "FP3D_LANDSCAPE" );
            bool changed = false;
            if( ImGui::Checkbox( fp3d_ui::text( "Enable Distant Terrain", "开启远景" ), &landscape ) ) {
                enabled.setValue( landscape ? "true" : "false" );
                changed = true;
            }
            auto &detail = get_options().get_option( "FP3D_LANDSCAPE_DETAIL" );
            bool advanced = detail.getValue() == "advanced";
            const char *off_label = fp3d_ui::text( "Disable Distant Terrain", "关闭远景" );
            const char *legacy_label = fp3d_ui::text( "Legacy Distant Terrain", "旧版远景" );
            const char *advanced_label = fp3d_ui::text( "Advanced Distant Terrain", "高级远景" );
            const char *current_label = !landscape ? off_label : ( advanced ? advanced_label : legacy_label );
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::BeginCombo( "##landscape_mode", current_label ) ) {
                if( ImGui::Selectable( off_label, !landscape ) ) {
                    enabled.setValue( "false" );
                    landscape = false;
                    changed = true;
                }
                if( ImGui::Selectable( legacy_label, landscape && !advanced ) ) {
                    detail.setValue( "legacy" );
                    enabled.setValue( "true" );
                    landscape = true;
                    advanced = false;
                    changed = true;
                }
                if( ImGui::Selectable( fp3d_ui::text( "Advanced Distant Terrain · Cataclysm Horizons", "高级远景 · Cataclysm Horizons" ), landscape && advanced ) ) {
                    detail.setValue( "advanced" );
                    enabled.setValue( "true" );
                    landscape = true;
                    advanced = true;
                    changed = true;
                }
                ImGui::EndCombo();
            }
            ImGui::BeginDisabled( !landscape );
            if( advanced ) {
                auto &distance = get_options().get_option( "FP3D_HORIZONS_DISTANCE" );
                ImGui::TextUnformatted( fp3d_ui::text( "Distant Terrain Range (Tiles)", "远景距离（格）" ) );
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::BeginCombo( "##horizons_distance", distance.getValue().c_str() ) ) {
                    for( int value : { 256, 512, 1024, 2048, 4096 } ) {
                        const auto label = std::to_string( value );
                        if( ImGui::Selectable( label.c_str(), distance.getValue() == label ) ) {
                            distance.setValue( value );
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                const char *const loads[] = { fp3d_ui::text( "Light", "低负载" ), fp3d_ui::text( "Balanced", "平衡" ), fp3d_ui::text( "High Performance", "高性能" ) };
                auto &load = get_options().get_option( "FP3D_HORIZONS_LOAD" );
                int index = get_option<int>( "FP3D_HORIZONS_LOAD" ) - 1;
                ImGui::TextUnformatted( fp3d_ui::text( "Generation Budget", "生成负载" ) );
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::Combo( "##horizons_load", &index, loads, IM_ARRAYSIZE( loads ) ) ) {
                    load.setValue( index + 1 );
                    changed = true;
                }
                const char *const qualities[] = { fp3d_ui::text( "Low", "低" ), fp3d_ui::text( "Medium", "中" ), fp3d_ui::text( "High", "高" ) };
                int quality = get_option<int>( "FP3D_HORIZONS_QUALITY" ) - 1;
                ImGui::TextUnformatted( fp3d_ui::text( "Distant Terrain Quality", "远景质量" ) );
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::Combo( "##horizons_quality", &quality, qualities, IM_ARRAYSIZE( qualities ) ) ) {
                    get_options().get_option( "FP3D_HORIZONS_QUALITY" ).setValue( quality + 1 );
                    changed = true;
                }
                bool shadows = get_option<bool>( "FP3D_HORIZONS_SHADOWS" );
                if( ImGui::Checkbox( fp3d_ui::text( "Automatic Distant Shadows", "高级远景自动投射阴影" ), &shadows ) ) {
                    get_options().get_option( "FP3D_HORIZONS_SHADOWS" ).setValue( shadows ? "true" : "false" );
                    changed = true;
                }
                bool hysteresis = get_option<bool>( "FP3D_HORIZONS_LOD_HYSTERESIS" );
                if( ImGui::Checkbox( fp3d_ui::text( "Stabilize LOD Switching", "稳定远景细节切换" ), &hysteresis ) ) {
                    get_options().get_option( "FP3D_HORIZONS_LOD_HYSTERESIS" ).setValue( hysteresis ? "true" : "false" );
                    changed = true;
                }
                bool lod_transition = get_option<bool>( "FP3D_HORIZONS_LOD_TRANSITIONS" );
                if( ImGui::Checkbox( fp3d_ui::text( "Gradual LOD Switching", "分批切换远景细节" ), &lod_transition ) ) {
                    get_options().get_option( "FP3D_HORIZONS_LOD_TRANSITIONS" ).setValue( lod_transition ? "true" : "false" );
                    changed = true;
                }
                bool cache = get_option<bool>( "FP3D_HORIZONS_CACHE" );
                if( ImGui::Checkbox( fp3d_ui::text( "Persistent Distant Terrain Cache", "持久化远景缓存" ), &cache ) ) {
                    get_options().get_option( "FP3D_HORIZONS_CACHE" ).setValue( cache ? "true" : "false" );
                    changed = true;
                }
                bool dh = get_option<bool>( "FP3D_HORIZONS_DH" );
                if( ImGui::Checkbox( fp3d_ui::text( "Use Iris Distant Horizons Shaders Automatically", "自动联动 Iris 原生 DH 程序" ), &dh ) ) {
                    get_options().get_option( "FP3D_HORIZONS_DH" ).setValue( dh ? "true" : "false" );
                    changed = true;
                }
            }
            ImGui::EndDisabled();
            return changed;
        }

        void draw_performance_page() {
            bool changed = false;
            int sound_marker_seconds = get_option<int>( "REALTIME_SOUND_MARKER_SECONDS" );
            if( ImGui::SliderInt( fp3d_ui::text( "Realtime Sound Marker Duration",
                                  "实时声音标记时长" ), &sound_marker_seconds, 1, 15, "%d s" ) ) {
                get_options().get_option( "REALTIME_SOUND_MARKER_SECONDS" ).setValue( sound_marker_seconds );
                slider_save_pending = true;
            }
            ImGui::SeparatorText( fp3d_ui::text( "Frame Presentation", "帧率与显示" ) );
            auto &limit = get_options().get_option( "FP3D_FPS_LIMIT" );
            const int current_limit = get_option<int>( "FP3D_FPS_LIMIT" );
            const auto frame_limit_label = []( int fps ) {
                return fps == 0 ? std::string( fp3d_ui::text( "Game Default", "使用游戏默认" ) ) :
                       std::to_string( fps ) + " FPS";
            };
            ImGui::TextUnformatted( fp3d_ui::text( "Frame Rate Limit", "帧率上限" ) );
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::BeginCombo( "##frame_limit", frame_limit_label( current_limit ).c_str() ) ) {
                for( int fps : fp3d_performance::frame_limits ) {
                    if( ImGui::Selectable( frame_limit_label( fps ).c_str(), current_limit == fps ) ) {
                        limit.setValue( fps );
                        changed = true;
                    }
                    if( current_limit == fps ) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            const auto &renderer = get_sdl_renderer();
            const char *driver = renderer ? SDL_GetRendererName( renderer.get() ) : nullptr;
            const char *vsync_label = fp3d_ui::text( "Vertical Sync", "垂直同步" );
            if( driver && SDL_strcmp( driver, "software" ) != 0 ) {
                const bool vsync_changed = draw_option_checkbox( vsync_label, "FP3D_VSYNC" );
                changed |= vsync_changed;
                ImGui::SetItemTooltip( "%s", fp3d_ui::text( "Sync presentation to the monitor to reduce tearing.",
                                       "与显示器刷新同步，减少画面撕裂。" ) );
                int active_vsync = 0;
                if( !vsync_changed && SDL_GetRenderVSync( renderer.get(), &active_vsync ) &&
                    ( active_vsync != 0 ) != get_option<bool>( "FP3D_VSYNC" ) ) {
                    ImGui::TextWrapped( "%s", fp3d_ui::text( "The renderer could not apply the VSync setting.",
                                        "当前渲染器未能应用垂直同步设置。" ) );
                }
            } else {
                bool unavailable = false;
                ImGui::BeginDisabled();
                ImGui::Checkbox( vsync_label, &unavailable );
                ImGui::EndDisabled();
            }

            ImGui::SeparatorText( fp3d_ui::text( "3D Rendering", "3D 渲染" ) );
            changed |= draw_render_scaling_options();
            changed |= draw_option_checkbox( fp3d_ui::text( "Experimental Multithreading (3D Terrain and Materials)",
                                             "实验性多线程（3D 地形和材质）" ),
                                             "FP3D_EXPERIMENTAL_TERRAIN_THREAD" );
            ImGui::SetItemTooltip( "%s", fp3d_ui::text(
                                       "Prepares terrain pages and Iris material maps in the background. Turn rules are unchanged.",
                                       "后台准备地形分页和 Iris 材质贴图，回合规则不变。" ) );

            ImGui::SeparatorText( fp3d_ui::text( "Player Model", "玩家角色模型" ) );
            changed |= draw_option_checkbox( fp3d_ui::text( "Secondary Bone Physics", "辅助骨骼物理" ),
                                             "FP3D_PLAYER_VRM_SPRINGS" );
            ImGui::BeginDisabled( !get_option<bool>( "FP3D_PLAYER_VRM_SPRINGS" ) );
            ImGui::TextUnformatted( fp3d_ui::text( "Model Physics Quality", "模型物理质量" ) );
            int physics = get_option<int>( "FP3D_PLAYER_PHYSICS_QUALITY" );
            ImGui::SetNextItemWidth( -1 );
            if( ImGui::Combo( "##physics_quality", &physics,
                              fp3d_ui::text( "Off\0Low\0Medium\0High\0", "关闭\0低\0中\0高\0" ) ) ) {
                get_options().get_option( "FP3D_PLAYER_PHYSICS_QUALITY" ).setValue( physics );
                changed = true;
            }
            ImGui::EndDisabled();
            changed |= draw_option_checkbox( fp3d_ui::text( "Model Outlines", "模型描边" ),
                                             "FP3D_PLAYER_VRM_OUTLINE" );
            changed |= draw_option_checkbox( fp3d_ui::text( "Player Model Disk Cache", "人物模型磁盘缓存" ),
                                             "FP3D_PLAYER_DISK_CACHE" );
            if( changed ) {
                options_write_failed = !get_options().save();
                ui_manager::invalidate_all_ui_adaptors();
            }
            ImGui::Spacing();
            if( ImGui::Button( fp3d_ui::text( "Open Classic Settings", "打开原版设置" ) ) ) {
                finish( graphics_options );
            }
        }

        void draw_controls() override {
            const char *const pages[] = {
                fp3d_ui::text( "Display Mode", "画面模式" ), fp3d_ui::text( "Controls", "操作键位" ), fp3d_ui::text( "Interface", "界面风格" ), fp3d_ui::text( "Shaders", "光影设置" ), fp3d_ui::text( "Performance", "性能设置" ), fp3d_ui::text( "Player Model", "玩家角色模型" ), fp3d_ui::text( "Distant Terrain", "远景" ), fp3d_ui::text( "Game Settings", "游戏设置" ),
#if defined(_WIN32)
                fp3d_ui::text( "API Settings", "API 设置" ),
#endif
            };
            const ImVec4 gold = ImGui::GetStyleColorVec4( ImGuiCol_CheckMark );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 1.f );
            fp3d_simple_ui::accent_text( fp3d_ui::text( "Mode Settings", "模式设置" ) );
            ImGui::Separator();
            const float footer = 2 * ImGui::GetFrameHeightWithSpacing() +
                                 ImGui::GetStyle().ItemSpacing.y;
            const float nav_width = ImGui::GetContentRegionAvail().x * .24f;
            const float icon_size = ImGui::GetFontSize() * .65f;
            if( ImGui::BeginChild( "##mode_navigation", ImVec2( nav_width, -footer ),
                                   ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened ) ) {
                ImGui::PushStyleVar( ImGuiStyleVar_ButtonTextAlign, ImVec2( 0, .5f ) );
                for( int i = 0; i < IM_ARRAYSIZE( pages ); ++i ) {
                    const bool selected = page == i;
                    const std::string label = "     " + std::string( pages[i] );
                    if( selection_button( label.c_str(), selected,
                                          ImVec2( -1, ImGui::GetFrameHeight() * 1.35f ) ) ) {
                        page = i;
                    }
                    if( selected ) {
                        ImGui::SetItemDefaultFocus();
                    }
                    const ImVec2 min = ImGui::GetItemRectMin();
                    const ImVec2 max = ImGui::GetItemRectMax();
                    const ImVec2 center( min.x + ImGui::GetStyle().FramePadding.x + icon_size * .65f,
                                         ( min.y + max.y ) / 2 );
                    ImGui::GetWindowDrawList()->AddNgon( center, icon_size * .6f,
                            ImGui::GetColorU32( selected ? ImGuiCol_CheckMark : ImGuiCol_TextDisabled ), 4 + i );
                }
                ImGui::PopStyleVar();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::PushID( page );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, ImVec4( .095f, .092f, .080f, .97f ) );
            if( ImGui::BeginChild( "##mode_content", ImVec2( 0, -footer ),
                                   ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding |
                                   ImGuiChildFlags_NavFlattened ) ) {
                fp3d_simple_ui::accent_text( pages[page] );
                ImGui::Spacing();
                switch( page ) {
                    case 0:
                        draw_view_page();
                        break;
                    case 1:
                        ImGui::TextWrapped( fp3d_ui::text( "Current selection: %s", "当前选择：%s" ), keys ? fp3d_ui::text( "Modern Controls", "现代键位" ) : fp3d_ui::text( "Classic Controls", "经典键位" ) );
                        ImGui::TextWrapped( fp3d_ui::text( "Edit three keybinding sets independently. The classic editor saves any changes.", "可独立编辑三套绑定，修改按键时由原有编辑器保存。" ) );
                        if( ImGui::Button( fp3d_ui::text( "Edit Classic Keybindings", "编辑经典原版键位" ), ImVec2( -1, 0 ) ) ) {
                            finish( edit_classic );
                        }
                        if( ImGui::Button( fp3d_ui::text( "Edit Modern 2D Keybindings", "编辑 2D 现代键位" ), ImVec2( -1, 0 ) ) ) {
                            finish( edit_modern_2d );
                        }
                        if( ImGui::Button( fp3d_ui::text( "Edit Modern 3D Keybindings", "编辑 3D 现代键位" ), ImVec2( -1, 0 ) ) ) {
                            finish( edit_modern_3d );
                        }
                        break;
                    case 2:
                        ImGui::TextWrapped( fp3d_ui::text( "Current selection: %s", "当前选择：%s" ), style ? fp3d_ui::text( "Modern UI", "现代 UI" ) : fp3d_ui::text( "Classic UI", "经典 UI" ) );
                        draw_hud_page();
                        break;
                    case 3:
                        draw_shader_page();
                        break;
                    case 5:
                        draw_player_model_page();
                        break;
                    case 7:
                        draw_game_page();
                        break;
                    case 6:
                        if( draw_distant_terrain_options() ) {
                            get_options().save();
                            ui_manager::invalidate_all_ui_adaptors();
                        }
                        break;
                    case 4:
                        draw_performance_page();
                        break;
#if defined(_WIN32)
                    case api_page:
                        draw_api_page();
                        break;
#endif
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopID();
            ImGui::Separator();
            ImGui::TextWrapped( "%s", iris_settings_write_failed ?
                                fp3d_ui::text( "Could not save shader settings.", "无法保存光影设置。" ) :
                                options_write_failed ?
                                fp3d_ui::text( "Could not save settings.", "无法保存设置。" ) :
#if defined(_WIN32)
                                fp3d_ui::text( "Apply base modes, camera view, shader pack and API settings. Other settings save automatically.", "基础模式、视角、光影包与 API 设置需应用，其余设置自动保存。" ) );
#else
                                fp3d_ui::text( "Apply base modes, camera view and shader pack settings. Other settings save automatically.", "基础模式、视角与光影包设置需应用，其余设置自动保存。" ) );
#endif
            if( ImGui::Button( fp3d_ui::text( "Reset Base Mode Defaults", "恢复基础模式默认" ) ) ) {
                use_defaults.fill( true );
                const auto value = []( int index ) {
                    return get_options().get_option( mode_options[index] ).getDefaultValue();
                };
                const auto default_view = value( 0 );
                view = default_view == "auto" ? fp3d_compositor::default_view_3d() : default_view == "3d";
                const auto default_keys = value( 1 );
                keys = default_keys == "auto" ? fp3d_compositor::default_modern_controls( view != 0 ) :
                       default_keys == "modern";
                const auto default_style = value( 2 );
                style = default_style == "auto" ? view : default_style == "hud";
            }
            const float actions_width = ImGui::CalcTextSize( fp3d_ui::text( "Cancel", "取消" ) ).x +
                                        ImGui::CalcTextSize( fp3d_ui::text( "Apply Settings", "应用设置" ) ).x +
                                        4 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x;
            ImGui::SameLine( ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - actions_width );
            if( ImGui::Button( fp3d_ui::text( "Cancel", "取消" ) ) ) {
                finish( cancel );
            }
            ImGui::SameLine();
            ImGui::PushStyleColor( ImGuiCol_Button, gold );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImVec4( .98f, .77f, .43f, 1 ) );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImVec4( .82f, .60f, .28f, 1 ) );
            ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( .10f, .075f, .035f, 1 ) );
            if( ImGui::Button( fp3d_ui::text( "Apply Settings", "应用设置" ) ) ) {
                apply_mode_settings();
            }
            ImGui::PopStyleColor( 4 );
            ImGui::PopStyleVar();
        }

    public:
        mode_settings( int &v, int &k, int &s ) : cataimgui::window( fp3d_ui::text( "Mode Settings", "模式设置" ),
                    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar ),
            view( v ), keys( k ), style( s ) {
            // Let ImGui raise the settings window on focus and keep its combo popups above it.
            force_to_back = true;
            window_flags &= ~ImGuiWindowFlags_NoBringToFrontOnFocus;
        }

        void draw() override {
            if( is_open ) {
                if( hud_layout_draft ) {
                    draw_hud_layout();
                    return;
                }
                ImGui::SetNextWindowBgAlpha( .95f );
                if( focus_window ) {
                    ImGui::SetNextWindowFocus();
                    focus_window = false;
                }
                cataimgui::window::draw();
                // Preview changes every frame, but serialize the options only once per drag.
                if( !ImGui::IsAnyItemActive() ) {
                    save_slider_changes();
                }
            }
        }

        void save() {
            const char *values[] = { view ? "3d" : "2d", keys ? "modern" : "classic",
                                     style ? "hud" : "classic" };
            for( size_t i = 0; i < mode_options.size(); ++i ) {
                auto &option = get_options().get_option( mode_options[i] );
                option.setValue( use_defaults[i] ? option.getDefaultValue() : values[i] );
            }
            get_options().save();
            fp3d_compositor::apply_modes( view != 0, keys != 0 );
            if( view ) {
                fp3d_compositor::set_camera_mode( static_cast<fp3d_camera::view_mode>( camera_mode ) );
            }
        }

        void run( input_context &original ) {
            input_context input( "FP3D_MODE_SETTINGS", keyboard_mode::keycode );
            input.register_action( "QUIT" );
            input.register_action( "CONFIRM" );
            // ImGui needs a new frame even for unbound motion, wheel and button events.
            // Otherwise handle_input restarts the timeout until the pointer stops.
            input.register_action( "COORDINATE" );
            input.register_action( "ANY_INPUT" );
            // Preserve a fast click's press and release across separate frames in settings popups.
            auto &trickle_events = ImGui::GetIO().ConfigInputTrickleEventQueue;
            restore_on_out_of_scope restore_trickle( trickle_events );
            trickle_events = true;
            do {
                is_open = true;
                focus_window = true;
                result = cancel;
                fp3d_compositor::set_input_context( "FP3D_MODE_SETTINGS" );
                while( is_open ) {
                    ui_manager::redraw();
                    if( !is_open ) {
                        break;
                    }
                    const bool editing = ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId ) ||
                                         ImGui::GetIO().WantTextInput;
                    const auto action = input.handle_input( 16 );
                    if( hud_layout_draft ) {
                        if( action == "QUIT" && !editing ) {
                            close_hud_layout();
                        }
                    } else if( action == "QUIT" && !editing ) {
                        finish( cancel );
                    } else if( action == "CONFIRM" && !editing && !ImGui::GetIO().NavActive ) {
                        apply_mode_settings();
                    }
                }
                if( result == apply ) {
                    save();
                    return;
                }
                if( result == cancel ) {
                    return;
                }
                if( result == graphics_options ) {
                    get_options().show( true );
                } else if( result == edit_classic ) {
                    original.display_menu();
                } else {
                    restore_on_out_of_scope restore_editor( editing_modifiers );
                    editing_modifiers = true;
                    auto profile = result == edit_modern_3d ? context() : modern_2d_context();
                    profile.display_menu();
                }
            } while( true );
        }

};
}

std::unique_ptr<cataimgui::window> create_mode_settings( int &view, int &keys, int &style )
{
    return std::make_unique<mode_settings>( view, keys, style );
}

void poll_player_cache()
{
    cache_panel().poll();
}

action_id display_bindings( input_context &original )
{
    int view = fp3d_compositor::view_3d() ? 1 : 0;
    int keys = fp3d_compositor::controls() == mode::original_2d ? 0 : 1;
    int style = fp3d_compositor::uses_hud() ? 1 : 0;
    mode_settings settings( view, keys, style );
    settings.run( original );
    return ACTION_NULL;
}
}
#endif
