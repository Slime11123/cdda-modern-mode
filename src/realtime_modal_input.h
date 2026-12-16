#pragma once

#include <functional>

class map;
enum action_id : int;

namespace realtime
{
// Only installed while a live world interaction is waiting in a native menu.
struct modal_input_state {
    std::function<bool()> idle;
    std::function<void()> resume;
    bool interrupted = false;
};

modal_input_state exchange_modal_input( modal_input_state state );
class scoped_settings_pause
{
    public:
        scoped_settings_pause();
        ~scoped_settings_pause();
        scoped_settings_pause( const scoped_settings_pause & ) = delete;
        scoped_settings_pause &operator=( const scoped_settings_pause & ) = delete;
    private:
        modal_input_state paused;
};

// Restrict a nested interaction without replacing the outer world clock.
class scoped_menu_target
{
    public:
        explicit scoped_menu_target( std::function<bool()> valid );
        ~scoped_menu_target();
        scoped_menu_target( const scoped_menu_target & ) = delete;
        scoped_menu_target &operator=( const scoped_menu_target & ) = delete;
    private:
        std::function<bool()> previous;
};

bool live_menu_active();
bool modal_input_interrupted();
bool native_menu_action( action_id action );
bool settings_menu_action( action_id action );
action_id show_action_categories( map &here );
} // namespace realtime
