#include "fp3d_input.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <future>
#include <cstdint>
#include <system_error>
#include <utility>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif
#include "fp3d_camera.h"
#include "fp3d_compositor.h"
#include "fp3d_hud.h"
#include "fp3d_iris_pack.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_simple_ui.h"
#include "fp3d_vrm_animation.h"
#include "fp3d_vrm_cache.h"
#include "fp3d_player_model_loader.h"
#include "cata_scope_helpers.h"
#include "avatar.h"
#include "game.h"
#include "map.h"
#include "vehicle.h"
#include "veh_type.h"
#include "input_context.h"
#include "input.h"
#include "translations.h"
#include "translation_manager.h"
#include "cata_imgui.h"
#include "imgui/imgui.h"
#include "ui_manager.h"
#include "options.h"
#include "sdl_wrappers.h"

namespace fp3d_input
{
namespace
{
bool editing_modifiers = false;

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

const char *model_history_option( player_model_source source )
{
    return source == player_model_source::vrm ? "FP3D_PLAYER_LAST_VRM" : "FP3D_PLAYER_LAST_PMX";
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
            status = "无法启动缓存管理。";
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
                status = "已请求校验并补建所选人物的缓存。";
            } else if( action == player_cache_action::clear ) {
                status = usage.bytes == 0 ? "人物磁盘缓存已清理。" : "部分人物缓存正在使用，已保留。";
            } else if( action == player_cache_action::trim && usage.bytes > fp3d_vrm::game_cache_limit() ) {
                status = "部分人物缓存正在使用，暂时超出容量上限。";
            }
        } catch( const std::exception & ) {
            status = "无法处理人物磁盘缓存。";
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

input_context modern_2d_context()
{
    input_context result( "MODERN_2D", keyboard_mode::keycode );
    result.register_action( "MODERN_2D_NORTH", to_translation( "2D现代 向北移动" ) );
    result.register_action( "MODERN_2D_SOUTH", to_translation( "2D现代 向南移动" ) );
    result.register_action( "MODERN_2D_WEST", to_translation( "2D现代 向西移动" ) );
    result.register_action( "MODERN_2D_EAST", to_translation( "2D现代 向东移动" ) );
    result.register_action( "MODERN_2D_WAIT", to_translation( "2D现代 等待一回合" ) );
    result.register_action( "MODERN_2D_RUN", to_translation( "2D现代 切换奔跑 / 行走" ) );
    result.register_action( "FP3D_INTERACT", to_translation( "2D 交互 / 长按情境操作" ) );
    result.register_action( "FP3D_HIGHLIGHT", to_translation( "按住高亮附近目标" ) );
    result.register_action( "FP3D_PANEL", to_translation( "2D现代 综合生存面板" ) );
    result.register_action( "FP3D_ACTIONS", to_translation( "2D现代 快捷行动菜单" ) );
    return result;
}

input_context context()
{
    input_context result( "FP3D", keyboard_mode::keycode );
    result.register_action( "FP3D_FORWARD", to_translation( "3D 前进（朝视角方向）" ) );
    result.register_action( "FP3D_BACKWARD", to_translation( "3D 后退" ) );
    result.register_action( "FP3D_LEFT", to_translation( "3D 向左移动" ) );
    result.register_action( "FP3D_RIGHT", to_translation( "3D 向右移动" ) );
    result.register_action( "FP3D_BINDINGS", to_translation( "2D / 3D 操作设置" ) );
    for( const auto &entry : {
             std::pair{ "FP3D_INTERACT", "3D 交互 / 长按情境操作" },
             std::pair{ "FP3D_PICKUP", "3D 拾取 / 长按附近物品" },
             std::pair{ "FP3D_ATTACK", "3D 准星近战 / 砸击（可按住）" },
             std::pair{ "FP3D_AIM", "3D 右键准星即时射击" },
             std::pair{ "FP3D_PANEL", "3D 综合生存面板" },
             std::pair{ "FP3D_RELOAD", "3D 装填手持武器" },
             std::pair{ "FP3D_RUN", "3D 切换奔跑" },
             std::pair{ "FP3D_CROUCH", "3D 切换蹲姿" },
             std::pair{ "FP3D_MAP", "3D 大地图" },
             std::pair{ "FP3D_WAIT", "3D 等待一回合" },
             std::pair{ "FP3D_STATUS", "3D 按住展开状态" },
             std::pair{ "FP3D_ACTIONS", "3D 快捷行动" }
         } ) {
        result.register_action( entry.first, to_translation( entry.second ) );
    }
    result.register_action( "FP3D_HIGHLIGHT", to_translation( "按住高亮俯视目标" ) );
    for( int slot = 1; slot <= 8; ++slot ) {
        result.register_action( "FP3D_SLOT_" + std::to_string( slot ),
                                to_translation( "3D 快捷栏切换手持" ) );
    }
    result.register_action( "FP3D_SLOT_NEXT", to_translation( "3D 下一个快捷栏" ) );
    result.register_action( "FP3D_SLOT_PREV", to_translation( "3D 上一个快捷栏" ) );
    return result;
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
        if( command == "FP3D_PANEL" || command == "FP3D_ACTIONS" ) {
            return command;
        }
        if( command == "MODERN_2D_WAIT" ) {
            return action_ident( ACTION_PAUSE );
        }
        if( command == "MODERN_2D_RUN" ) {
            return action_ident( ACTION_TOGGLE_RUN );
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
                 std::pair{ "FP3D_RUN", ACTION_TOGGLE_RUN },
                 std::pair{ "FP3D_CROUCH", ACTION_TOGGLE_CROUCH },
                 std::pair{ "FP3D_WAIT", ACTION_PAUSE }
             } ) {
            if( command == entry.first ) {
                return action_ident( entry.second );
            }
        }
        if( command == "FP3D_PANEL" || command == "FP3D_MAP" || command == "FP3D_ACTIONS" ||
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
             "FP3D_PICKUP_LONG", "FP3D_ATTACK", "FP3D_AIM", "FP3D_PANEL", "FP3D_MAP", "FP3D_ACTIONS",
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
    if( input.sequence.empty() ) {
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
            pending.push_back( it->second.command );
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
    if( !mouse_action && command != "FP3D_INTERACT" && command != "FP3D_PICKUP" && command != "FP3D_ATTACK" &&
        command != "FP3D_AIM" && command != "FP3D_STATUS" && command != "FP3D_RUN" &&
        command != "FP3D_CROUCH" ) {
        return false;
    }
    if( buttons.count( key ) ) {
        return true;
    }
    const bool immediate = mouse_action || command == "FP3D_ATTACK" || command == "FP3D_AIM" ||
                           command == "FP3D_STATUS" || command == "FP3D_RUN" || command == "FP3D_CROUCH";
    buttons.emplace( key, held{ command, now, immediate } );
    if( command == "FP3D_STATUS" ) {
        expanded = true;
    } else if( immediate && pending.size() < 4 ) {
        pending.push_back( mouse_action || command == "FP3D_RUN" || command == "FP3D_CROUCH" ?
                           resolve( mode::first_person_3d, input, 0 ) : command );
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
        if( !button.fired && ( button.command == "FP3D_INTERACT" || button.command == "FP3D_PICKUP" ) ) {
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
        int result = cancel;
        int camera_mode = static_cast<int>( fp3d_compositor::preferred_camera() );
        bool focus_window = true;
        std::array<bool, 3> use_defaults{};
        std::vector<fp3d_shaderpacks::entry> shader_entries;
        std::string scan_message;
        std::uint64_t iris_settings_revision = 0;
        std::vector<std::string> iris_screen_path;
        fp3d_iris::shader_configuration iris_settings_draft;
        bool iris_settings_write_failed = false;
        std::string player_model_message;
        int player_preview_action = 0;
        int player_preview_activity = 0;
        float player_preview_yaw = 0.f;
        float player_preview_zoom = 1.f;
        float player_preview_drag_yaw = 0.f;

        cataimgui::bounds get_bounds() override {
            return { -1, -1, .85f, .85f };
        }

        void finish( result_code value ) {
            result = value;
            is_open = false;
        }

        void scan_shaders() {
            shader_entries = fp3d_shaderpacks::scan( &scan_message );
            if( scan_message.empty() ) {
                scan_message = "光影包列表已刷新";
            }
        }

        void draw_iris_settings( const fp3d_shaderpacks::iris_selection &selection ) {
            const auto &pack = *selection.source;
            if( iris_settings_revision != selection.revision ) {
                iris_settings_revision = selection.revision;
                iris_settings_draft = pack.configuration;
                iris_screen_path.clear();
                iris_settings_write_failed = false;
            }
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
                ImGui::TreeNode( "选项诊断" ) ) {
                for( const auto &diagnostic : pack.settings.diagnostics ) {
                    ImGui::TextWrapped( "%s", diagnostic.c_str() );
                }
                ImGui::TreePop();
            }
            if( pack.settings.options.empty() && pack.settings.profiles.empty() &&
                pack.configuration_warning.empty() ) {
                return;
            }
            ImGui::SeparatorText( "光影包设置" );
            if( !iris_screen_path.empty() ) {
                if( ImGui::Button( "返回上一级" ) ) {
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
                            return name.empty() ? std::string( "默认设置" ) : label( "profile." + name, name );
                        };
                        const auto current = profile_name( iris_settings_draft.profile );
                        ImGui::TextUnformatted( "光影预设" );
                        ImGui::SetNextItemWidth( -1 );
                        if( ImGui::BeginCombo( "##preset", current.c_str() ) ) {
                            if( ImGui::Selectable( "默认设置", iris_settings_draft.profile.empty() ) ) {
                                iris_settings_draft = {};
                            }
                            for( const auto &[name, profile] : pack.settings.profiles ) {
                                ImGui::PushID( name.c_str() );
                                if( ImGui::Selectable( profile_name( name ).c_str(),
                                                       iris_settings_draft.profile == name ) ) {
                                    iris_settings_draft = { name, {} };
                                }
                                ImGui::PopID();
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
            if( ImGui::Button( "应用并保存" ) ) {
                iris_settings_write_failed = !fp3d_shaderpacks::apply_iris_configuration( iris_settings_draft );
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if( ImGui::Button( "恢复默认值" ) ) {
                iris_settings_draft = {};
                iris_settings_write_failed = false;
            }
            if( iris_settings_write_failed ) {
                ImGui::TextUnformatted( "无法保存光影设置。" );
            }
        }

        void draw_iris_option( const fp3d_iris::pack_source &pack, const std::string &name,
                               const fp3d_iris::shader_option &option, const std::string &language ) {
            const auto label = [&]( const std::string &key, const std::string &fallback ) {
                return fp3d_iris::shader_setting_label( pack.properties, language, key, fallback );
            };
            const std::string option_label = label( "option." + name, name );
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

        void draw_shader_page() {
            if( shader_entries.empty() ) {
                scan_shaders();
                if( scan_message == "光影包列表已刷新" ) {
                    scan_message.clear();
                }
            }
            ImGui::TextWrapped( "光影只作用于 3D 世界。" );
            ImGui::Spacing();
            ImGui::TextUnformatted( "光影包" );
            const std::string active_id = fp3d_shaderpacks::selected();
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
            ImGui::SetItemTooltip( "刷新光影包列表" );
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
                ImGui::TextWrapped( "找不到当前光影包。刷新列表或选择其他光影包。" );
            }
            if( refresh ) {
                scan_shaders();
            }
            if( !scan_message.empty() ) {
                ImGui::TextWrapped( "%s", scan_message.c_str() );
            }
            const auto iris = fp3d_shaderpacks::selected_iris_pack();
            if( iris.source && iris.source->error.empty() ) {
                draw_iris_settings( iris );
            }
            ImGui::Separator();
            if( ImGui::Button( "打开光影包文件夹" ) ) {
                fp3d_shaderpacks::open_folder();
            }
            ImGui::SameLine();
            if( ImGui::Button( "复制路径" ) ) {
                ImGui::SetClipboardText( fp3d_shaderpacks::directory().c_str() );
            }
            ImGui::SameLine();
            if( ImGui::Button( "重载当前光影" ) ) {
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
            const auto store_preferences = [&]() {
                player_model_message = get_options().save() ? "" : "无法保存人物模型设置。";
            };
            const auto choose = [&]( const std::string &id ) {
                if( selection != id ) {
                    if( source != player_model_source::tiles ) {
                        get_options().get_option( model_history_option( source ) ).setValue( selection );
                    }
                    player_preview_yaw = 0.f;
                    player_preview_zoom = 1.f;
                }
                get_options().get_option( "FP3D_PLAYER_VRM" ).setValue( id );
                selection = id;
                source = model_source( selection );
                if( source != player_model_source::tiles ) {
                    get_options().get_option( model_history_option( source ) ).setValue( selection );
                }
                store_preferences();
            };
            const auto &entries = catalog.result.entries;
            const float equal_width = ( ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x ) / 3.f;
            const bool single_row = equal_width >= ImGui::CalcTextSize( "原版人物贴图" ).x +
                                    2 * ImGui::GetStyle().FramePadding.x;
            const float mode_width = single_row ? equal_width : -FLT_MIN;
            if( selection_button( "原版人物贴图", source == player_model_source::tiles, ImVec2( mode_width, 0 ) ) &&
                source != player_model_source::tiles ) {
                choose( "" );
            }
            for( const auto &[label, kind] : { std::pair{ "VRM", player_model_source::vrm },
                       std::pair{ "MMD", player_model_source::mmd } } ) {
                if( single_row ) {
                    ImGui::SameLine();
                }
                const auto history = entries.find( get_option<std::string>( model_history_option( kind ) ) );
                const auto matches = [&]( const auto &item ) {
                    return model_source( item.first ) == kind && item.second.error.empty();
                };
                const auto candidate = history != entries.end() && matches( *history ) ? history :
                                       std::find_if( entries.begin(), entries.end(), matches );
                ImGui::BeginDisabled( candidate == entries.end() && source != kind );
                if( selection_button( label, source == kind, ImVec2( mode_width, 0 ) ) &&
                    source != kind && candidate != entries.end() ) {
                    choose( candidate->first );
                }
                ImGui::EndDisabled();
            }

            auto selected = entries.find( selection );
            const std::string shown = selected != entries.end() && !selected->second.name.empty() ?
                                      selected->second.name : selection.empty() ? "请选择人物模型" : selection;
            ImGui::SetNextItemWidth( -FLT_MIN );
            if( ImGui::BeginCombo( "##vrm_model_list", shown.c_str() ) ) {
                for( const auto &[id, entry] : entries ) {
                    if( source != player_model_source::tiles && model_source( id ) != source ) {
                        continue;
                    }
                    ImGui::PushID( id.c_str() );
                    const bool current = id == selection;
                    const std::string label = entry.name.empty() || entry.name == id ? id :
                                              entry.name + "  (" + id + ")";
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
            if( ImGui::Button( "刷新模型列表" ) ) {
                catalog.refresh();
                fp3d_compositor::reload_player_model();
                player_model_message.clear();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if( ImGui::Button( "打开模型文件夹" ) &&
                !open_model_folder( fp3d_player_model::game_model_directory() ) ) {
                player_model_message = "无法打开 playermodels 文件夹。";
            }
            if( catalog.worker.valid() ) {
                ImGui::TextDisabled( "%s", "正在读取模型目录…" );
            } else if( !catalog.result.error.empty() ) {
                ImGui::TextWrapped( "%s", catalog.result.error.c_str() );
            } else if( entries.empty() ) {
                ImGui::TextWrapped( "%s", "将 .vrm 或 .pmx 模型放入 playermodels 后刷新列表。" );
            }
            selected = entries.find( selection );
            if( selected != entries.end() ) {
                const auto &entry = selected->second;
                if( !entry.error.empty() ) {
                    ImGui::TextWrapped( "模型读取失败：%s", entry.error.c_str() );
                } else if( entry.format == fp3d_vrm::format_version::pmx20 ||
                           entry.format == fp3d_vrm::format_version::pmx21 ) {
                    ImGui::TextDisabled( "%s", entry.format == fp3d_vrm::format_version::pmx21 ? "PMX 2.1" : "PMX 2.0" );
                } else {
                    ImGui::TextDisabled( "%s", entry.format == fp3d_vrm::format_version::vrm1 ? "VRM 1.0" : "VRM 0.x" );
                    if( !entry.humanoid || !entry.expressions || !entry.look_at || !entry.spring_bones ) {
                        ImGui::TextWrapped( "模型缺少%s%s%s%s。", entry.humanoid ? "" : " 人形骨骼",
                                           entry.expressions ? "" : " 表情数据",
                                           entry.look_at ? "" : " 视线数据", entry.spring_bones ? "" : " 弹簧骨骼" );
                    }
                }
            }

            const float layout_width = ImGui::GetContentRegionAvail().x;
            const bool split = !selection.empty() && layout_width >= ImGui::GetFontSize() * 30.f &&
                               ImGui::BeginTable( "##vrm_preview_and_controls", 2, ImGuiTableFlags_SizingStretchProp );
            if( split ) {
                ImGui::TableSetupColumn( "预览", ImGuiTableColumnFlags_WidthStretch, 1.1f );
                ImGui::TableSetupColumn( "外观", ImGuiTableColumnFlags_WidthStretch );
                ImGui::TableNextColumn();
            }
            const float preview_side = std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 16.f );
            std::optional<fp3d_player_model::model_features> features;
            if( !selection.empty() && preview_side > 0 ) {
                constexpr const char *actions[] = { "待机", "走路", "跑步", "蹲伏", "蹲着走", "死亡" };
                static_assert( IM_ARRAYSIZE( actions ) == static_cast<int>( fp3d_player_model::player_action::count ) );
                ImGui::TextUnformatted( "预览动作" );
                const int per_row = preview_side >= ImGui::GetFontSize() * 14.f ? 3 : 2;
                for( int i = 0; i < IM_ARRAYSIZE( actions ); ++i ) {
                    if( i % per_row != 0 ) {
                        ImGui::SameLine();
                    }
                    if( ImGui::RadioButton( actions[i], &player_preview_action, i ) ) {
                        player_preview_activity = 0;
                    }
                }
                constexpr const char *activities[] = {
                    "无扩展动作", "游泳", "踩水", "驾驶", "坐姿", "挥击", "瞄准", "射击", "换弹", "受击",
                    "跪下", "跪地作业", "从跪姿起身", "交谈", "高处拾取",
                    "收割", "播种", "浇水", "砍树", "躺下", "起身", "吃东西", "喝水", "思考", "翻找",
                    "站立作业", "建造", "睡眠", "轻度健身", "中度健身", "高强度健身", "极限健身", "倾听", "地面拾取"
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
                    const float dx = ImGui::GetMouseDragDelta( ImGuiMouseButton_Left ).x;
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
                        ImGui::SetItemTooltip( "%s", "拖动旋转，滚轮缩放" );
                    } else if( !preview.error.empty() ) {
                        ImGui::TextWrapped( "预览加载失败：%s", preview.error.c_str() );
                    } else {
                        ImGui::TextDisabled( "%s", "正在加载人物预览…" );
                    }
                }
            }

            if( split ) {
                ImGui::TableNextColumn();
            }
            int scale = get_option<int>( "FP3D_PLAYER_VRM_SCALE" );
            ImGui::TextUnformatted( "模型大小" );
            ImGui::SetNextItemWidth( std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 16.f ) );
            if( ImGui::SliderInt( "##vrm_scale", &scale, 50, 150, "%d%%" ) ) {
                get_options().get_option( "FP3D_PLAYER_VRM_SCALE" ).setValue( std::to_string( scale ) );
            }
            if( ImGui::IsItemDeactivatedAfterEdit() ) {
                store_preferences();
            }
            constexpr std::pair<const char *, const char *> preferences[] = {
                { "FP3D_PLAYER_VRM_BLINK", "自动眨眼" },
                { "FP3D_PLAYER_VRM_GAZE", "眼球跟随" },
                { "FP3D_PLAYER_VRM_SPRINGS", "头发及衣物物理" },
                { "FP3D_PLAYER_VRM_OUTLINE", "材质描边" },
                { "FP3D_PLAYER_WIND", "风速联动" }
            };
            for( const auto &[key, label] : preferences ) {
                bool enabled = get_option<bool>( key );
                if( ImGui::Checkbox( label, &enabled ) ) {
                    get_options().get_option( key ).setValue( enabled ? "true" : "false" );
                    store_preferences();
                }
            }
            int physics_quality = get_option<int>( "FP3D_PLAYER_PHYSICS_QUALITY" );
            const char *quality_labels[] = { "关闭", "低", "中", "高" };
            ImGui::SetNextItemWidth( std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 10.f ) );
            if( ImGui::Combo( "物理质量", &physics_quality, quality_labels, IM_ARRAYSIZE( quality_labels ) ) ) {
                get_options().get_option( "FP3D_PLAYER_PHYSICS_QUALITY" ).setValue( std::to_string( physics_quality ) );
                store_preferences();
            }
            if( features && ( !features->humanoid || !features->blink || !features->look_at ||
                              !features->secondary_motion ) ) {
                ImGui::TextWrapped( "此模型缺少%s%s%s%s。", features->humanoid ? "" : " 基础人形骨骼",
                                    features->blink ? "" : " 眨眼表情", features->look_at ? "" : " 视线控制",
                                    features->secondary_motion ? "" : " 可用物理结构" );
            }
            if( split ) {
                ImGui::EndTable();
            }
            if( ImGui::CollapsingHeader( "缓存管理" ) ) {
                auto &panel = cache_panel();
                panel.poll();
                const auto cache = fp3d_vrm::game_cache_directory();
                bool enabled = get_option<bool>( "FP3D_PLAYER_DISK_CACHE" );
                if( ImGui::Checkbox( "启用人物磁盘缓存", &enabled ) ) {
                    get_options().get_option( "FP3D_PLAYER_DISK_CACHE" ).setValue( enabled ? "true" : "false" );
                    store_preferences();
                }
                int capacity = get_option<int>( "FP3D_PLAYER_CACHE_LIMIT" );
                ImGui::SetNextItemWidth( std::min( ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 9.f ) );
                if( ImGui::InputInt( "容量上限 (MiB)", &capacity, 256 ) ) {
                    get_options().get_option( "FP3D_PLAYER_CACHE_LIMIT" ).setValue(
                        std::to_string( std::clamp( capacity, 256, 8192 ) ) );
                }
                if( ImGui::IsItemDeactivatedAfterEdit() ) {
                    store_preferences();
                    panel.start( player_cache_action::trim );
                }
                constexpr const char *labels[] = {
                    "目录索引", "模型", "贴图", "基础动作映射", "扩展动作映射", "VMD", "缩略图"
                };
                static_assert( std::size( labels ) == fp3d_vrm::cache_categories.size() );
                ImGui::Text( "占用 %.1f MiB / %d MiB", static_cast<double>( panel.usage.bytes ) /
                             fp3d_vrm::cache_mib, get_option<int>( "FP3D_PLAYER_CACHE_LIMIT" ) );
                if( ImGui::TreeNode( "分类占用" ) ) {
                    for( std::size_t i = 0; i < std::size( labels ); ++i ) {
                        ImGui::Text( "%s  %.2f MiB", labels[i], static_cast<double>( panel.usage.categories[i] ) /
                                     fp3d_vrm::cache_mib );
                    }
                    ImGui::TreePop();
                }
                ImGui::BeginDisabled( panel.worker.valid() );
                if( ImGui::Button( "清理人物磁盘缓存" ) ) {
                    panel.start( player_cache_action::clear );
                }
                ImGui::EndDisabled();
                ImGui::BeginDisabled( panel.worker.valid() || !enabled || selection.empty() );
                if( ImGui::Button( "重建所选人物缓存" ) ) {
                    panel.start( player_cache_action::rebuild );
                }
                ImGui::EndDisabled();
                std::error_code error;
                const bool present = std::filesystem::is_directory( cache, error );
                ImGui::BeginDisabled( !present );
                if( ImGui::Button( "打开人物缓存文件夹" ) && !open_model_folder( cache ) ) {
                    player_model_message = "无法打开人物缓存文件夹。";
                }
                ImGui::EndDisabled();
                if( !panel.status.empty() ) {
                    ImGui::TextWrapped( "%s", panel.status.c_str() );
                }
                if( std::chrono::steady_clock::now() - panel.inspected > std::chrono::seconds( 5 ) ) {
                    panel.start( player_cache_action::inspect );
                }
            }
            if( ImGui::Button( "恢复人物模型默认设置" ) ) {
                auto &player_model = get_options().get_option( "FP3D_PLAYER_VRM" );
                player_model.setValue( player_model.getDefaultValue() );
                get_options().get_option( "FP3D_PLAYER_LAST_VRM" ).setValue( "" );
                get_options().get_option( "FP3D_PLAYER_LAST_PMX" ).setValue( "" );
                get_options().get_option( "FP3D_PLAYER_VRM_SCALE" ).setValue( "100" );
                auto &physics = get_options().get_option( "FP3D_PLAYER_PHYSICS_QUALITY" );
                physics.setValue( physics.getDefaultValue() );
                for( const auto &[key, label] : preferences ) {
                    auto &option = get_options().get_option( key );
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

        void draw_hud_page() {
            ImGui::TextUnformatted( "现代 UI 大小" );
            ImGui::TextWrapped( "%s", "各面板独立缩放（含文字和图标），每档 25%，范围 25%～200%。修改自动保存，重新打开游戏后仍然生效。" );
            ImGui::Separator();
            for( const auto &panel : fp3d_hud::panel_settings ) {
                ImGui::PushID( panel.option );
                int step = get_option<int>( panel.option ) / 25;
                const std::string format = std::to_string( step * 25 ) + "%%";
                ImGui::TextUnformatted( panel.label );
                ImGui::SameLine();
                bool visible = get_option<bool>( panel.visibility_option );
                if( ImGui::Checkbox( "显示##hud_visible", &visible ) ) {
                    get_options().get_option( panel.visibility_option ).setValue( visible ? "true" : "false" );
                    get_options().save();
                }
                ImGui::SetNextItemWidth( -1 );
                if( ImGui::SliderInt( "##hud_size", &step, 1, 8, format.c_str(),
                                     ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp ) ) {
                    get_options().get_option( panel.option ).setValue( std::to_string( step * 25 ) );
                    get_options().save();
                }
                ImGui::PopID();
            }
            if( ImGui::Button( "恢复默认大小" ) ) {
                for( const auto &panel : fp3d_hud::panel_settings ) {
                    auto &option = get_options().get_option( panel.option );
                    option.setValue( option.getDefaultValue() );
                }
                get_options().save();
            }
            ImGui::SameLine();
            if( ImGui::Button( "恢复默认显示" ) ) {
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

        void draw_view_page() {
            draw_mode_choice( 0, "渲染模式", "2D", "3D", view );
            if( use_defaults[1] && get_options().get_option( mode_options[1] ).getDefaultValue() == "auto" ) {
                keys = fp3d_compositor::default_modern_controls( view != 0 );
            }
            if( use_defaults[2] && get_options().get_option( mode_options[2] ).getDefaultValue() == "auto" ) {
                style = view;
            }
            draw_mode_choice( 1, "键位模式", "经典键位", "现代键位", keys );
            draw_mode_choice( 2, "UI 模式", "经典 UI", "现代 UI", style );
            if( view ) {
                ImGui::Separator();
                fp3d_simple_ui::accent_text( "3D 专属设置" );
                ImGui::TextUnformatted( "视角" );
                ImGui::SetNextItemWidth( -1 );
                ImGui::Combo( "##camera", &camera_mode, "第一人称\0上帝视角\0第三人称\0" );
                ImGui::TextWrapped( "F6 循环切换第一人称、上帝视角、第三人称；第三人称用鼠标转向，滚轮调整镜头距离。" );
                ImGui::Spacing();
                fp3d_simple_ui::accent_text( "角色与怪物大小" );
                ImGui::TextWrapped( "%s", "3D 视角中怪物与 NPC 贴图的显示比例，50%～130%，默认 80%。以脚底为缩放锚点；地图坐标、碰撞体积、攻击与交互范围、2D 视角比例均不变。两者可分别调整，修改自动保存。" );
                struct actor_scale_setting {
                    const char *option;
                    const char *label;
                };
                static constexpr std::array<actor_scale_setting, 2> actor_scales = {{
                        { "FP3D_MONSTER_SCALE", "怪物大小" },
                        { "FP3D_NPC_SCALE", "NPC 大小" }
                    }};
                for( const auto &setting : actor_scales ) {
                    ImGui::PushID( setting.option );
                    int percent = get_option<int>( setting.option );
                    ImGui::TextUnformatted( setting.label );
                    ImGui::SetNextItemWidth( -1 );
                    if( ImGui::SliderInt( "##actor_scale", &percent, 50, 130, "%d%%",
                                          ImGuiSliderFlags_AlwaysClamp ) ) {
                        get_options().get_option( setting.option ).setValue( std::to_string( percent ) );
                        get_options().save();
                    }
                    ImGui::PopID();
                }
            }
        }

        void draw_controls() override {
            constexpr const char *pages[] = {
                "画面模式", "操作键位", "界面风格", "光影设置", "性能设置", "玩家角色模型", "远景"
            };
            const ImVec4 gold = ImGui::GetStyleColorVec4( ImGuiCol_CheckMark );
            ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 1.f );
            fp3d_simple_ui::accent_text( "模式设置" );
            ImGui::Separator();
            const float footer = 2 * ImGui::GetFrameHeightWithSpacing() +
                                 ImGui::GetStyle().ItemSpacing.y;
            const float nav_width = ImGui::GetContentRegionAvail().x * .24f;
            const float icon_size = ImGui::GetFontSize() * .65f;
            if( ImGui::BeginChild( "##mode_navigation", ImVec2( nav_width, -footer ),
                                   ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                                   ImGuiWindowFlags_NoScrollbar ) ) {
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
                        ImGui::TextWrapped( "当前选择：%s", keys ? "现代键位" : "经典键位" );
                        ImGui::TextWrapped( "可独立编辑三套绑定，修改按键时由原有编辑器保存。" );
                        if( ImGui::Button( "编辑经典原版键位", ImVec2( -1, 0 ) ) ) {
                            finish( edit_classic );
                        }
                        if( ImGui::Button( "编辑 2D 现代键位", ImVec2( -1, 0 ) ) ) {
                            finish( edit_modern_2d );
                        }
                        if( ImGui::Button( "编辑 3D 现代键位", ImVec2( -1, 0 ) ) ) {
                            finish( edit_modern_3d );
                        }
                        break;
                    case 2:
                        ImGui::TextWrapped( "当前选择：%s", style ? "现代 UI" : "经典 UI" );
                        draw_hud_page();
                        break;
                    case 3:
                        draw_shader_page();
                        break;
                    case 5:
                        draw_player_model_page();
                        break;
                    case 6: {
                        bool landscape = get_option<bool>( "FP3D_LANDSCAPE" );
                        bool changed = false;
                        if( ImGui::Checkbox( "开启远景", &landscape ) ) {
                            get_options().get_option( "FP3D_LANDSCAPE" ).setValue( landscape ? "true" : "false" );
                            changed = true;
                        }
                        ImGui::BeginDisabled( !landscape );
                        auto &detail = get_options().get_option( "FP3D_LANDSCAPE_DETAIL" );
                        bool advanced = detail.getValue() == "advanced";
                        ImGui::SetNextItemWidth( -1 );
                        if( ImGui::BeginCombo( "##landscape_mode", advanced ? "高级远景" : "旧版远景" ) ) {
                            if( ImGui::Selectable( "旧版远景", !advanced ) ) {
                                detail.setValue( "legacy" );
                                advanced = false;
                                changed = true;
                            }
                            if( ImGui::Selectable( "高级远景 · Cataclysm Horizons", advanced ) ) {
                                detail.setValue( "advanced" );
                                advanced = true;
                                changed = true;
                            }
                            ImGui::EndCombo();
                        }
                        if( advanced ) {
                            auto &distance = get_options().get_option( "FP3D_HORIZONS_DISTANCE" );
                            ImGui::TextUnformatted( "远景距离（格）" );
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
                            static constexpr const char *loads[] = { "低负载", "平衡", "高性能" };
                            auto &load = get_options().get_option( "FP3D_HORIZONS_LOAD" );
                            int index = get_option<int>( "FP3D_HORIZONS_LOAD" ) - 1;
                            ImGui::TextUnformatted( "生成负载" );
                            ImGui::SetNextItemWidth( -1 );
                            if( ImGui::Combo( "##horizons_load", &index, loads, IM_ARRAYSIZE( loads ) ) ) {
                                load.setValue( index + 1 );
                                changed = true;
                            }
                            static constexpr const char *qualities[] = { "低", "中", "高" };
                            int quality = get_option<int>( "FP3D_HORIZONS_QUALITY" ) - 1;
                            ImGui::TextUnformatted( "远景质量" );
                            ImGui::SetNextItemWidth( -1 );
                            if( ImGui::Combo( "##horizons_quality", &quality, qualities, IM_ARRAYSIZE( qualities ) ) ) {
                                get_options().get_option( "FP3D_HORIZONS_QUALITY" ).setValue( quality + 1 );
                                changed = true;
                            }
                            bool cache = get_option<bool>( "FP3D_HORIZONS_CACHE" );
                            if( ImGui::Checkbox( "持久化远景缓存", &cache ) ) {
                                get_options().get_option( "FP3D_HORIZONS_CACHE" ).setValue( cache ? "true" : "false" );
                                changed = true;
                            }
                            bool dh = get_option<bool>( "FP3D_HORIZONS_DH" );
                            if( ImGui::Checkbox( "自动联动 Iris 原生 DH 程序", &dh ) ) {
                                get_options().get_option( "FP3D_HORIZONS_DH" ).setValue( dh ? "true" : "false" );
                                changed = true;
                            }
                        }
                        ImGui::EndDisabled();
                        if( changed ) {
                            get_options().save();
                            ui_manager::invalidate_all_ui_adaptors();
                        }
                        break;
                    }
                    case 4:
                        ImGui::TextWrapped( "原版图形设置可调整缩放、窗口和图块。当前 SDL3 GPU 后端暂未提供独立的帧率限制、垂直同步或渲染距离选项。" );
                        if( ImGui::Button( "打开原版设置" ) ) {
                            finish( graphics_options );
                        }
                        break;
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopID();
            ImGui::Separator();
            ImGui::TextWrapped( "基础模式与视角需应用。键位、HUD、光影、人物模型和远景设置自动保存。" );
            if( ImGui::Button( "恢复基础模式默认" ) ) {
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
            const float actions_width = ImGui::CalcTextSize( "取消" ).x +
                                        ImGui::CalcTextSize( "应用设置" ).x +
                                        4 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x;
            ImGui::SameLine( ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - actions_width );
            if( ImGui::Button( "取消" ) ) {
                finish( cancel );
            }
            ImGui::SameLine();
            ImGui::PushStyleColor( ImGuiCol_Button, gold );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImVec4( .98f, .77f, .43f, 1 ) );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImVec4( .82f, .60f, .28f, 1 ) );
            ImGui::PushStyleColor( ImGuiCol_Text, ImVec4( .10f, .075f, .035f, 1 ) );
            if( ImGui::Button( "应用设置" ) ) {
                finish( apply );
            }
            ImGui::PopStyleColor( 4 );
            ImGui::PopStyleVar();
        }

    public:
        mode_settings( int &v, int &k, int &s ) : cataimgui::window( "模式设置",
                    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar ),
            view( v ), keys( k ), style( s ) {
            // Let ImGui raise the settings window on focus and keep its combo popups above it.
            force_to_back = true;
            window_flags &= ~ImGuiWindowFlags_NoBringToFrontOnFocus;
        }

        void draw() override {
            if( is_open ) {
                ImGui::SetNextWindowBgAlpha( .95f );
                if( focus_window ) {
                    ImGui::SetNextWindowFocus();
                    focus_window = false;
                }
                cataimgui::window::draw();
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
                    const bool combo_open = ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId );
                    const auto action = input.handle_input( 16 );
                    if( action == "QUIT" && !combo_open ) {
                        finish( cancel );
                    } else if( action == "CONFIRM" && !combo_open && !ImGui::GetIO().NavActive ) {
                        finish( apply );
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
