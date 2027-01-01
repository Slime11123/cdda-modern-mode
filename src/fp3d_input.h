#pragma once
#ifndef CATA_SRC_FP3D_INPUT_H
#define CATA_SRC_FP3D_INPUT_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <functional>
#include <optional>
#include <string>
#include <memory>
#include <deque>
#include <map>
#include <set>
#include "input_enums.h"
#include "action.h"

namespace cataimgui
{
class window;
}
class input_context;
class avatar;
class map;
class vehicle;
struct input_event;
namespace realtime
{
struct movement_intent;
}
namespace fp3d_input
{
enum class mode { original_2d, modern_2d, first_person_3d };
mode next_mode( mode controls );
input_context modern_2d_context();
input_context context();
bool modifier_binding_editor();
bool is_mode_settings_key( const input_event &event );
void register_world_actions( input_context &world );
// One physical press, classified at the input boundary. No world mutations.
class gestures
{
        struct held {
            std::string command;
            unsigned started = 0;
            bool fired = false;
        };
        std::map<std::pair<input_event_t, int>, held> buttons;
        std::deque<std::string> pending;
        bool expanded = false;
        unsigned hold_delay_ms = 250;
    public:
        unsigned hold_delay() const { return hold_delay_ms; }
        bool holding() const { return !buttons.empty(); }
        // Session setting for interact, pickup and reload. Changing it cancels held input.
        void set_hold_delay( int milliseconds );
        bool event( const input_event &input, bool down, unsigned now,
                    mode profile = mode::first_person_3d );
        bool mouse_button( unsigned button, bool down, unsigned now );
        std::string poll( unsigned now );
        void cancel();
        bool expanded_hud() const {
            return expanded;
        }
};
gestures &world_gestures();
// Translate profile commands into native actions; never change world state.
std::string resolve( mode controls, const input_event &event, float yaw, bool driving = false );
realtime::movement_intent resolve_realtime_movement( mode controls, float heading,
        const std::function<bool( int )> &key_held, bool run, bool crouch );
// Per local keyboard, shared between the world loop and nested live menus.
class movement_keys
{
        std::set<int> menu_keys;
    public:
        realtime::movement_intent resolve( mode controls, float heading,
                                           const std::function<bool( int )> &key_held, bool run, bool crouch,
                                           bool in_menu );
        realtime::movement_intent sample( mode controls, float heading, bool run, bool in_menu );
};
// Guest play uses the same saved keyboard profiles as local real-time play.
std::optional<int> match_peer_shortcut( const std::string &category, const std::string &action,
        unsigned modifiers, const std::function<bool( int )> &pressed );
std::optional<int> peer_shortcut_pressed( const std::string &category, const std::string &action );
bool peer_key_down( int key );
bool peer_key_released( int key );
bool vehicle_controls();
vehicle *vehicle_controls_at( const avatar &you, const map &here );
std::unique_ptr<cataimgui::window> create_mode_settings( int &view, int &keys, int &style );
void poll_player_cache();
action_id display_bindings( input_context &original );
}
#endif
#endif
