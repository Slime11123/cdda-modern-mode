#include "input_context.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <type_traits>
#include <utility>

#include "realtime_modal_input.h"

#include "action.h"
#include "cata_imgui.h"
#include "cata_scope_helpers.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "color.h"
#include "coordinates.h"
#include "cuboid_rectangle.h"
#include "cursesdef.h"
#include "do_turn.h"
#include "game.h"
#include "help.h"
#include "fp3d_ui_language.h"
#include "imgui/imgui.h"
#include "input.h"
#include "map.h"
#include "options.h"
#include "output.h"
#include "point.h"
#include "popup.h"
#include "sdltiles.h" // IWYU pragma: keep
#include "string_formatter.h"
#include "string_input_popup.h"
#include "translations.h"
#include "ui_manager.h"

#if defined(ENABLE_FP3D)
#include "fp3d_compositor.h"
#include "fp3d_menu.h"
#include "fp3d_input.h"
#include "fp3d_interaction.h"
#include "fp3d_npc_dialogue.h"
#endif

enum class kb_menu_status {
    remove, reset, add, add_global, execute, show, filter
};

class keybindings_ui : public cataimgui::window
{
        // colors of the keybindings
        const nc_color global_key = c_light_gray;
        const nc_color h_global_key = h_light_gray;
        const nc_color local_key = c_light_green;
        const nc_color h_local_key = h_light_green;
        const nc_color unbound_key = c_light_red;
        const nc_color h_unbound_key = h_light_red;
        input_context *ctxt;
    public:
        // current status: adding/removing/reseting/executing/showing keybindings
        kb_menu_status status = kb_menu_status::show, last_status = kb_menu_status::execute;

        // keybindings help
        std::vector<std::string> legend;
        std::vector<std::pair<std::string, std::string>> buttons;
        int width = 0;
        std::vector<std::string> filtered_registered_actions;
        std::string hotkeys;
        int highlight_row_index = -1;
        int clicked_row_index = -1;
        size_t scroll_offset = 0;
        //std::string filter_text;
        keybindings_ui( bool permit_execute_action, input_context *parent );
        void init();

    protected:
        cataimgui::bounds get_bounds() override;
        void draw_controls() override;
        void on_resized() override {
            init();
        };
};

static const std::string default_context_id( "default" );
static const std::string language_toggle_action( "toggle_language_to_en" );

static bool accepts_action_input( const std::string &action, input_event_t type )
{
    // This global action is present in every context. An old mouse binding must
    // not steal a click from a map, menu, or other control.
    return action != language_toggle_action || type == input_event_t::keyboard_char ||
           type == input_event_t::keyboard_code || type == input_event_t::gamepad;
}

template <class T1, class T2>
struct ContainsPredicate {
    const T1 &container;

    explicit ContainsPredicate( const T1 &container ) : container( container ) { }

    // Operator overload required to leverage std functional interface.
    bool operator()( T2 c ) {
        return std::find( container.begin(), container.end(), c ) != container.end();
    }
};

bool input_context::action_uses_input( const std::string &action_id,
                                       const input_event &event ) const
{
    if( !accepts_action_input( action_id, event.type ) ) {
        return false;
    }
    const auto &events = inp_mngr.get_action_attributes( action_id, category ).input_events;
    return std::find( events.begin(), events.end(), event ) != events.end();
}

std::string input_context::get_conflicts(
    const input_event &event, const std::string &ignore_action ) const
{
    return enumerate_as_string( registered_actions.begin(), registered_actions.end(),
    [ this, &event, &ignore_action ]( const std::string & action ) {
        return action != ignore_action && action_uses_input( action, event )
               ? get_action_name( action ) : std::string();
    } );
}

void input_context::clear_conflicting_keybindings( const input_event &event,
        const std::string &ignore_action )
{
    // The default context is always included to cover cases where the same
    // keybinding exists for the same action in both the global and local
    // contexts.
    input_manager::t_actions &default_actions = inp_mngr.action_contexts[default_context_id];
    input_manager::t_actions &category_actions = inp_mngr.action_contexts[category];

    for( const std::string &registered_action : registered_actions ) {
        if( registered_action == ignore_action ) {
            continue;
        }
        input_manager::t_actions::iterator default_action = default_actions.find( registered_action );
        input_manager::t_actions::iterator category_action = category_actions.find( registered_action );
        if( default_action != default_actions.end() ) {
            std::vector<input_event> &events = default_action->second.input_events;
            events.erase( std::remove( events.begin(), events.end(), event ), events.end() );
        }
        if( category_action != category_actions.end() ) {
            std::vector<input_event> &events = category_action->second.input_events;
            events.erase( std::remove( events.begin(), events.end(), event ), events.end() );
        }
    }
}

static const std::string CATA_ERROR = "ERROR";
static const std::string ANY_INPUT = "ANY_INPUT";
static const std::string HELP_KEYBINDINGS = "HELP_KEYBINDINGS";
static const std::string COORDINATE = "COORDINATE";
static const std::string TIMEOUT = "TIMEOUT";
static const std::string QUIT_MODAL = "QUIT";
static const std::string QUIT_TEXT = "TEXT.QUIT";
static const std::string QUIT_UILIST = "UILIST.QUIT";
static realtime::modal_input_state modal_input;

realtime::modal_input_state realtime::exchange_modal_input( modal_input_state state )
{
    return std::exchange( modal_input, std::move( state ) );
}

realtime::scoped_settings_pause::scoped_settings_pause() :
    paused( exchange_modal_input( {} ) )
{
}

realtime::scoped_settings_pause::~scoped_settings_pause()
{
    exchange_modal_input( std::move( paused ) );
    if( modal_input.resume ) {
        modal_input.resume();
    }
}

realtime::scoped_menu_target::scoped_menu_target( std::function<bool()> valid )
{
    if( modal_input.idle ) {
        previous = std::move( modal_input.idle );
        modal_input.idle = [this, valid = std::move( valid )] {
            return valid() && previous() && valid();
        };
    }
}

realtime::scoped_menu_target::~scoped_menu_target()
{
    if( previous ) {
        modal_input.idle = std::move( previous );
    }
}

bool realtime::live_menu_active()
{
    return static_cast<bool>( modal_input.idle );
}

bool realtime::modal_input_interrupted()
{
    return modal_input.interrupted;
}

const std::string &input_context::input_to_action( const input_event &inp ) const
{
#if defined(TILES) && defined(ENABLE_FP3D)
    // Buttons can invoke registered callback actions even without a key binding.
    if( inp.type == input_event_t::error && !inp.text.empty() && is_registered_action( inp.text ) &&
        accepts_action_input( inp.text, inp.type ) ) {
        return inp.text;
    }
#endif
    for( const std::string &action : registered_actions ) {
        if( action_uses_input( action, inp ) ) {
            return action;
        }
    }
#if defined(ENABLE_FP3D)
    // The native LOOK window uses character input even in a key-code world.
    // Keep its explicit bindings first, then allow the modern nearby shortcut.
    if( category == "LOOK" && is_registered_action( "LIST_ITEMS" ) &&
        ( inp.type == input_event_t::keyboard_char || inp.type == input_event_t::keyboard_code ) ) {
        const auto mode = fp3d_compositor::controls();
        if( mode != fp3d_input::mode::original_2d &&
            fp3d_input::resolve( mode, inp, 0.f ) == "listitems" ) {
            static const std::string nearby = "LIST_ITEMS";
            return nearby;
        }
    }
    // Preserve simple custom character shortcuts while gameplay bypasses IMEs.
    // Explicit key-code bindings above always take precedence.
    if( category == "DEFAULTMODE" && ( fp3d_compositor::captures_game_input() || fp3d_compositor::modern_2d_input() ) &&
        inp.type == input_event_t::keyboard_code && inp.sequence.size() == 1 &&
        !inp.modifiers.count( keymod_t::ctrl ) && !inp.modifiers.count( keymod_t::alt ) ) {
        int key = inp.sequence.front();
        const bool shift = inp.modifiers.count( keymod_t::shift );
        if( key >= ' ' && key <= '~' && ( !shift || ( key >= 'a' && key <= 'z' ) ) ) {
            if( shift ) {
                key = key - 'a' + 'A';
            }
            return input_to_action( input_event( key, input_event_t::keyboard_char ) );
        }
    }
#endif
    return CATA_ERROR;
}

#if defined(__ANDROID__)
std::list<input_context *> input_context::input_context_stack;

void input_context::register_manual_key( manual_key mk )
{
    // Prevent duplicates
    for( const manual_key &manual_key : registered_manual_keys )
        if( manual_key.key == mk.key ) {
            return;
        }

    registered_manual_keys.push_back( mk );
}

void input_context::register_manual_key( int key, const std::string text )
{
    // Prevent duplicates
    for( const manual_key &manual_key : registered_manual_keys )
        if( manual_key.key == key ) {
            return;
        }

    registered_manual_keys.push_back( manual_key( key, text ) );
}
#endif

void input_context::register_action( const std::string &action_descriptor )
{
    register_action( action_descriptor, translation() );
}

void input_context::register_action( const std::string &action_descriptor,
                                     const translation &name )
{
    if( action_descriptor == "ANY_INPUT" ) {
        registered_any_input = true;
    } else if( action_descriptor == "COORDINATE" ) {
        handling_coordinate_input = true;
    }

    if( std::find( registered_actions.begin(), registered_actions.end(),
                   action_descriptor ) == registered_actions.end() ) {
        registered_actions.push_back( action_descriptor );
    }
    if( !name.empty() ) {
        action_name_overrides[action_descriptor] = name;
    }
}

std::vector<input_event> input_context::keys_bound_to( const std::string &action_descriptor,
        const int maximum_modifier_count,
        const bool restrict_to_printable,
        const bool restrict_to_keyboard ) const
{
    std::vector<input_event> result;
    const std::vector<input_event> &events = inp_mngr.get_input_for_action( action_descriptor,
            category );
    for( const input_event &events_event : events ) {
        // Ignore non-keyboard input
        if( ( !restrict_to_keyboard || ( events_event.type == input_event_t::keyboard_char
                                         || events_event.type == input_event_t::keyboard_code ) )
            && is_event_type_enabled( events_event.type )
            && events_event.sequence.size() == 1
            && ( maximum_modifier_count < 0
                 || events_event.modifiers.size() <= static_cast<size_t>( maximum_modifier_count ) ) ) {
            if( !restrict_to_printable || ( events_event.sequence.front() < 0xFF &&
                                            events_event.sequence.front() != ' ' &&
                                            isprint( events_event.sequence.front() ) ) ) {
                result.emplace_back( events_event );
            }
        }
    }
    return result;
}

std::string input_context::get_available_single_char_hotkeys( std::string requested_keys )
{
    for( const auto &registered_action : registered_actions ) {

        const std::vector<input_event> &events = inp_mngr.get_input_for_action( registered_action,
                category );
        for( const input_event &events_event : events ) {
            // Only consider keyboard events without modifiers
            if( events_event.type == input_event_t::keyboard_char && events_event.modifiers.empty() ) {
                requested_keys.erase( std::remove_if( requested_keys.begin(), requested_keys.end(),
                                                      ContainsPredicate<std::vector<int>, char>(
                                                              events_event.sequence ) ),
                                      requested_keys.end() );
            }
        }
    }

    return requested_keys;
}

bool input_context::disallow_lower_case_or_non_modified_letters( const input_event &evt )
{
    const int ch = evt.get_first_input();
    switch( evt.type ) {
        case input_event_t::keyboard_char:
            // std::lower from <cctype> is undefined outside unsigned char range
            // and std::lower from <locale> may throw bad_cast for some locales
            return ch < 'a' || ch > 'z';
        case input_event_t::keyboard_code:
            return !( evt.modifiers.empty() && ( ( ch >= 'a' && ch <= 'z' ) || ( ch >= 'A' && ch <= 'Z' ) ) );
        default:
            return true;
    }
}

bool input_context::allow_all_keys( const input_event & )
{
    return true;
}

std::string input_context::get_desc( const std::string &action_descriptor,
                                     const unsigned int max_limit,
                                     const input_context::input_event_filter &evt_filter ) const
{
    if( action_descriptor == "ANY_INPUT" ) {
        return "(*)"; // * for wildcard
    }

    bool is_local = false;
    const std::vector<input_event> &events = inp_mngr.get_input_for_action( action_descriptor,
            category, &is_local );

    if( events.empty() ) {
        if( is_local ) {
            bool global_empty = inp_mngr.get_input_for_action( action_descriptor ).empty();
            return global_empty ? _( "Unbound locally!" ) : _( "Unbound locally!  Underlying global." );
        } else {
            return _( "Unbound globally!" );
        }
    }

    std::vector<input_event> inputs_to_show;
    for( const input_event &event : events ) {
        if( is_event_type_enabled( event.type ) && evt_filter( event ) ) {
            inputs_to_show.push_back( event );
        }

        if( max_limit > 0 && inputs_to_show.size() == max_limit ) {
            break;
        }
    }

    if( inputs_to_show.empty() ) {
        return pgettext( "keybinding", "None applicable" );
    }

    const std::string separator = inputs_to_show.size() > 2 ? _( ", or " ) : _( " or " );
    std::string rval;
    for( size_t i = 0; i < inputs_to_show.size(); ++i ) {
        rval += inputs_to_show[i].long_description();

        // We're generating a list separated by "," and "or"
        if( i + 2 == inputs_to_show.size() ) {
            rval += separator;
        } else if( i + 1 < inputs_to_show.size() ) {
            rval += ", ";
        }
    }
    return rval;
}


std::string input_context::get_button_text( const std::string &action_descriptor ) const
{
    std::string action_name = get_action_name( action_descriptor );
    if( action_name.empty() ) {
        action_name = action_descriptor;
    }
    return get_button_text( action_descriptor, action_name );
}

std::string input_context::get_button_text( const std::string &action_descriptor,
        const std::string &action_text ) const
{
    if( action_descriptor == "ANY_INPUT" ) {
        return ""; // what sort of crazy button would this be?
    }

    bool is_local = false;
    const std::vector<input_event> &events = inp_mngr.get_input_for_action( action_descriptor,
            category, &is_local );
    if( events.empty() ) {
        return action_text;
    }

    std::vector<input_event> inputs_to_show;
    for( const input_event &event : events ) {
        if( is_event_type_enabled( event.type ) ) {
            inputs_to_show.push_back( event );
        }
    }

    if( inputs_to_show.empty() ) {
        return action_text;
    } else {
        return string_format( "[%s] %s", inputs_to_show[0].long_description(), action_text );
    }
}

std::string input_context::get_desc(
    const std::string &action_descriptor,
    const std::string &text,
    const input_context::input_event_filter &evt_filter,
    const translation &inline_fmt,
    const translation &separate_fmt ) const
{
    if( action_descriptor == "ANY_INPUT" ) {
        //~ keybinding description for anykey
        return string_format( separate_fmt, pgettext( "keybinding", "any" ), text );
    }

    const auto &events = inp_mngr.get_input_for_action( action_descriptor, category );

    bool na = true;
    for( const input_event &evt : events ) {
        if( is_event_type_enabled( evt.type ) && evt_filter( evt ) ) {
            na = false;
            if( ( evt.type == input_event_t::keyboard_char || evt.type == input_event_t::keyboard_code ) &&
                evt.modifiers.empty() && evt.sequence.size() == 1 ) {
                const int ch = evt.get_first_input();
                if( ch > ' ' && ch <= '~' ) {
                    const std::string key = utf32_to_utf8( ch );
                    const int pos = ci_find_substr( text, key );
                    if( pos >= 0 ) {
                        return string_format( inline_fmt, text.substr( 0, pos ),
                                              key, text.substr( pos + key.size() ) );
                    }
                }
            }
        }
    }

    if( na ) {
        //~ keybinding description for unbound or non-applicable keys
        return string_format( separate_fmt, pgettext( "keybinding", "n/a" ), text );
    } else {
        return string_format( separate_fmt, get_desc( action_descriptor, 1, evt_filter ), text );
    }
}

std::string input_context::get_desc(
    const std::string &action_descriptor,
    const std::string &text,
    const input_event_filter &evt_filter ) const
{

    // Keybinding tips
    static const translation inline_fmt = to_translation(
            //~ %1$s: action description text before key,
            //~ %2$s: key description,
            //~ %3$s: action description text after key.
            "keybinding", "%1$s[<color_light_green>%2$s</color>]%3$s" );
    static const translation separate_fmt = to_translation(
            // \u00A0 is the non-breaking space
            //~ %1$s: key description,
            //~ %2$s: action description.
            "keybinding", "[<color_light_green>%1$s</color>]\u00A0%2$s" );

    return get_desc( action_descriptor, text, evt_filter, inline_fmt,
                     separate_fmt );
}

std::string input_context::describe_key_and_name( const std::string &action_descriptor,
        const input_context::input_event_filter &evt_filter ) const
{
    return get_desc( action_descriptor, get_action_name( action_descriptor ), evt_filter );
}

const std::string &input_context::handle_input()
{
    return handle_input( timeout );
}

const std::string &input_context::handle_input( const int timeout )
{
#if defined(ENABLE_FP3D)
    const bool direction_menu = category == "DEFAULTMODE" && fp3d_menu::bound_to( *this );
    fp3d_compositor::set_input_context( direction_menu ? "MODERN_DIRECTION" : category );
#endif
    const int old_timeout = inp_mngr.get_timeout();
#if defined(ENABLE_FP3D)
    // Native activities and auto-move poll DEFAULTMODE without waiting.
    const bool nonblocking = direction_menu || ( timeout >= 0 ? timeout : old_timeout ) == 0;
    fp3d_menu::controls menu( *this, category, registered_actions );
    const auto started = menu.visible() ? SDL_GetTicks() : 0;
#endif
    if( timeout >= 0 ) {
        inp_mngr.set_timeout( timeout );
    }
    next_action.type = input_event_t::error;
    const std::string *result = &CATA_ERROR;
    while( true ) {

#if defined(ENABLE_FP3D)
        const bool fp3d_world = !nonblocking && ( category == "DEFAULTMODE" || category == "FP3D_BUILD" ) && fp3d_compositor::captures_game_input();
        const bool modern_tiles = !nonblocking && category == "DEFAULTMODE" &&
                                  fp3d_compositor::modern_2d_input();
        const bool fp3d_idle = !nonblocking && category == "DEFAULTMODE" &&
                               ( fp3d_compositor::turn_based() || modern_tiles );
        inp_mngr.set_timeout( fp3d_idle ? 16 : timeout >= 0 ? timeout : old_timeout );
        if( fp3d_world || modern_tiles ) {
            // The overhead camera consumes its own right-click and hands the world
            // dispatcher one plain secondary select, which opens the same dropdown
            // modern 2D uses on the picked tile.
            if( fp3d_compositor::take_secondary_select( &next_action.mouse_pos ) ) {
                next_action.type = input_event_t::mouse;
                next_action.sequence = { static_cast<int>( MouseInput::RightButtonPressed ) };
                next_action.text = action_ident( ACTION_SEC_SELECT );
                result = &next_action.text;
                break;
            }
            const auto intent = fp3d_input::world_gestures().poll( SDL_GetTicks() );
            if( !intent.empty() && is_registered_action( intent ) ) {
                next_action.text = intent;
                result = &next_action.text;
                break;
            }
        }
#endif
        // Wake periodically while a realtime world is behind this menu.
        const int wait = inp_mngr.get_timeout();
        if( modal_input.idle && wait != 0 ) {
            static bool updating_modal_world = false;
            if( !updating_modal_world && !modal_input.interrupted ) {
                restore_on_out_of_scope restore_updating( updating_modal_world );
                updating_modal_world = true;
                modal_input.interrupted = !modal_input.idle();
            }
            if( modal_input.interrupted ) {
                // Discard the previous raw key as well as the action. Some menus
                // check hotkeys before handling the cancellation action.
                for( const auto *quit : { &QUIT_UILIST, &QUIT_TEXT, &QUIT_MODAL } ) {
                    if( is_registered_action( *quit ) ) {
                        next_action = input_event();
                        result = quit;
                        break;
                    }
                }
                if( result != &CATA_ERROR ) {
                    break;
                }
            } else {
                inp_mngr.set_timeout( wait < 0 ? 20 : std::min( wait, 20 ) );
            }
        }
#if defined(TILES) && defined(ENABLE_FP3D)
        // Give ImGui the mouse release even for loops that normally block until
        // a mapped key arrives. Keep the native blink and realtime deadlines.
        if( menu.visible() ) {
            ui_manager::redraw_invalidated();
            const std::string command = menu.take();
            if( !command.empty() ) {
                next_action = input_event();
                coordinate_input_received = false;
                next_action.text = command;
                result = &next_action.text;
                break;
            }
            const int delay = inp_mngr.get_timeout();
            inp_mngr.set_timeout( delay < 0 ? 24 : std::min( delay, 24 ) );
        }
#endif
        next_action = inp_mngr.get_input_event( preferred_keyboard_mode );
#if defined(TILES) && defined(ENABLE_FP3D)
        if( menu.visible() ) {
            if( menu.intercept( next_action ) ) {
                continue;
            }
            if( next_action.type == input_event_t::timeout && wait != 0 &&
                ( menu.pointer_busy() || ( !modal_input.idle &&
                  ( wait < 0 || SDL_GetTicks() - started < static_cast<Uint64>( wait ) ) ) ) ) {
                continue;
            }
        }
#endif
#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
        if( !nonblocking && category == "DEFAULTMODE" && next_action.type == input_event_t::timeout &&
            g && fp3d_npc_dialogue::on_idle() ) {
            g->invalidate_main_ui_adaptor();
            ui_manager::redraw_invalidated();
        }
#endif
#if defined(ENABLE_FP3D)
        if( !nonblocking && category == "DEFAULTMODE" ) {
            if( const auto hud = fp3d_compositor::pending_hud_input(); !hud.empty() ) {
                next_action.text = hud;
                result = &next_action.text;
                break;
            }
        }
        // SDL consumes the physical right-click while polling. Dispatch it
        // before handling timeouts or another event from the same poll batch.
        if( !nonblocking && category == "DEFAULTMODE" &&
            fp3d_compositor::captures_game_input() &&
            fp3d_compositor::take_secondary_select( &next_action.mouse_pos ) ) {
            next_action.type = input_event_t::mouse;
            next_action.sequence = { static_cast<int>( MouseInput::RightButtonPressed ) };
            next_action.text = action_ident( ACTION_SEC_SELECT );
            result = &next_action.text;
            break;
        }
#endif
#if defined(ENABLE_FP3D)
        if( fp3d_idle && next_action.type == input_event_t::timeout ) {
            // The classic input loop decides when the configured turn has elapsed.
            if( timeout <= 0 || get_option<float>( "TURN_DURATION" ) <= classic_turn_duration_zero ) {
                continue;
            }
        }
#endif
#if defined(ENABLE_FP3D)
        // DEFAULTMODE binds Escape to main_menu, not QUIT. Dispatch cancellation
        // before the ordinary key map so pending 3D targeting cannot trap input.
        if( category == "DEFAULTMODE" && fp3d_compositor::overhead() &&
            fp3d_interaction::direction_selection_pending() &&
            ( next_action.type == input_event_t::keyboard_code ||
              next_action.type == input_event_t::keyboard_char ) ) {
            const int key = next_action.get_first_input();
            if( key == KEY_ESCAPE || key == static_cast<int>( keycode::escape ) ) {
                next_action.text = "FP3D_CANCEL_DIRECTION";
                result = &next_action.text;
                break;
            }
            if( fp3d_input::context().input_to_action( next_action ) == "FP3D_INTERACT" ||
                ( key == 'e' && next_action.modifiers.empty() ) ) {
                next_action.text = "FP3D_INTERACT";
                result = &next_action.text;
                break;
            }
        }
        if( category == "DEFAULTMODE" && fp3d_compositor::requested() &&
            fp3d_input::is_mode_settings_key( next_action ) ) {
            next_action.text = action_ident( ACTION_KEYBINDINGS );
            result = &next_action.text;
            break;
        }
        if( category == "DEFAULTMODE" && fp3d_compositor::modern_2d_input() ) {
            const auto mapped = fp3d_input::resolve( fp3d_input::mode::modern_2d,
                                next_action, 0, fp3d_input::vehicle_controls() );
            if( !mapped.empty() && is_registered_action( mapped ) ) {
                next_action.text = mapped;
                result = &next_action.text;
                break;
            }
        }
        if( ( category == "DEFAULTMODE" || category == "FP3D_BUILD" ) && fp3d_compositor::captures_game_input() ) {
            const auto mapped = fp3d_input::resolve( fp3d_compositor::controls(),
                                next_action, fp3d_compositor::movement_heading(),
                                fp3d_input::vehicle_controls() );
            if( !mapped.empty() && is_registered_action( mapped ) ) {
                next_action.text = mapped;
                result = &next_action.text;
                break;
            }
        }
#endif
        if( next_action.type == input_event_t::timeout ) {
            result = &TIMEOUT;
            break;
        }

        const std::string &action = input_to_action( next_action );

        // Only a real keyboard or gamepad binding may change the global language.
        if( action == language_toggle_action && accepts_action_input( action, next_action.type ) && g ) {
            g->toggle_language_to_en();
            ui_manager::invalidate_all_ui_adaptors();
            ui_manager::redraw_invalidated();
        }

        // Special help action
        if( action == "HELP_KEYBINDINGS" ) {
#if defined(ENABLE_FP3D)
            // The main game dispatcher opens the three-profile selector.
            if( category == "DEFAULTMODE" && fp3d_compositor::controls() != fp3d_input::mode::original_2d ) {
                result = &action;
                break;
            }
#endif
            realtime::scoped_settings_pause pause;
            inp_mngr.reset_timeout();
            display_menu();
            inp_mngr.set_timeout( timeout );
            result = &HELP_KEYBINDINGS;
            break;
        }

        if( next_action.type == input_event_t::mouse
            && !handling_coordinate_input && action == CATA_ERROR ) {
            continue; // Ignore mouse movement.
        }
        coordinate_input_received = true;
        coordinate = next_action.mouse_pos;

        if( action != CATA_ERROR ) {
            result = &action;
            break;
        }

        // If we registered to receive any input, return ANY_INPUT
        // to signify that an unregistered key was pressed.
        if( registered_any_input ) {
            result = &ANY_INPUT;
            break;
        }

        // If it's an invalid key, just keep looping until the user
        // enters something proper.
    }
    inp_mngr.set_timeout( old_timeout );
    return *result;
}

void input_context::register_directions()
{
    register_cardinal();
    register_action( "LEFTUP" );
    register_action( "LEFTDOWN" );
    register_action( "RIGHTUP" );
    register_action( "RIGHTDOWN" );
}

void input_context::register_updown()
{
    register_action( "UP" );
    register_action( "DOWN" );
}

void input_context::register_leftright()
{
    register_action( "LEFT" );
    register_action( "RIGHT" );
}

void input_context::register_cardinal()
{
    register_updown();
    register_leftright();
}

void input_context::register_navigate_ui_list()
{
    register_action( "UP", to_translation( "Move cursor up" ) );
    register_action( "DOWN", to_translation( "Move cursor down" ) );
    register_action( "SCROLL_UP", to_translation( "Move cursor up" ) );
    register_action( "SCROLL_DOWN", to_translation( "Move cursor down" ) );
    register_action( "PAGE_UP", to_translation( "Fast scroll up" ) );
    register_action( "PAGE_DOWN", to_translation( "Fast scroll down" ) );
    register_action( "HOME", to_translation( "Scroll to top" ) );
    register_action( "END", to_translation( "Scroll to bottom" ) );
}

// rotate a delta direction clockwise
// dx and dy are -1, 0, or +1. Rotate the indicated direction 1/8 turn clockwise.
static void rotate_direction_cw( int &dx, int &dy )
{
    // convert to
    // 0 1 2
    // 3 4 5
    // 6 7 8
    int dir_num = ( dy + 1 ) * 3 + dx + 1;
    // rotate to
    // 1 2 5
    // 0 4 8
    // 3 6 7
    static const std::array<int, 9> rotate_direction_vec = {{ 1, 2, 5, 0, 4, 8, 3, 6, 7 }};
    dir_num = rotate_direction_vec[dir_num];
    // convert back to -1,0,+1
    dx = dir_num % 3 - 1;
    dy = dir_num / 3 - 1;
}

// This templating ensures that only coord_point with origin::relative is accepted.
// See src/coords_fwd.h and src/coordinates.h
template<typename Point, coords::scale Scale>
static std::optional<coords::coord_point<Point, coords::origin::relative, Scale>>
        get_direction( const std::string &action, bool iso_mode )
{
    using CoordPoint = coords::coord_point<Point, coords::origin::relative, Scale>;
    static const auto noop = static_cast<CoordPoint( * )( CoordPoint )>( []( CoordPoint p ) {
        return p;
    } );
    static const auto rotate = static_cast<CoordPoint( * )( CoordPoint )>( []( CoordPoint p ) {
        rotate_direction_cw( p.x(), p.y() );
        return p;
    } );
    const auto transform = iso_mode && g->is_tileset_isometric() ? rotate : noop;

    if( action == "UP" ) {
        return transform( CoordPoint::north );
    } else if( action == "DOWN" ) {
        return transform( CoordPoint::south );
    } else if( action == "LEFT" ) {
        return transform( CoordPoint::west );
    } else if( action == "RIGHT" ) {
        return transform( CoordPoint::east );
    } else if( action == "LEFTUP" ) {
        return transform( CoordPoint::north_west );
    } else if( action == "RIGHTUP" ) {
        return transform( CoordPoint::north_east );
    } else if( action == "LEFTDOWN" ) {
        return transform( CoordPoint::south_west );
    } else if( action == "RIGHTDOWN" ) {
        return transform( CoordPoint::south_east );
    } else {
        return std::nullopt;
    }
}

std::optional<tripoint_rel_ms> input_context::get_direction_rel_ms( const std::string &action )
const
{
    return get_direction<tripoint, coords::ms>( action, iso_mode );
}

std::optional<tripoint_rel_omt> input_context::get_direction_rel_omt( const std::string &action )
const
{
    return get_direction<tripoint, coords::omt>( action, iso_mode );
}

// Custom set of hotkeys that explicitly don't include the hardcoded
// alternative hotkeys, which mustn't be included so that the hardcoded
// hotkeys do not show up beside entries within the window.
static const std::string display_help_hotkeys =
    "abcdefghijkpqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:;'\",/<>?!@#$%^&*()_[]\\{}|`~";

namespace
{
enum class fallback_action {
    add_local,
    add_global,
    remove,
    reset,
    execute,
};
} // namespace
static const std::map<fallback_action, int> fallback_keys = {
    { fallback_action::add_local, '+' },
    { fallback_action::add_global, '=' },
    { fallback_action::remove, '-' },
    { fallback_action::reset, '*' },
    { fallback_action::execute, '.' },
};

keybindings_ui::keybindings_ui( bool permit_execute_action,
                                input_context *parent ) : cataimgui::window( _( "KEYBINDINGS" ), ImGuiWindowFlags_NoNav )
{
    this->ctxt = parent;

    legend.push_back( colorize( _( "Unbound keys" ), unbound_key ) );
    legend.push_back( colorize( _( "Keybinding active only on this screen" ), local_key ) );
    legend.push_back( colorize( _( "Keybinding active globally" ), global_key ) );
    legend.push_back( colorize( _( "* User customized" ), global_key ) );
    if( permit_execute_action ) {
        legend.push_back( string_format(
                              _( "Press %c to execute action\n" ),
                              fallback_keys.at( fallback_action::execute ) ) );
    }
    buttons.assign( {
        {
            "REMOVE", string_format( _( "[<color_yellow>%c</color>] Remove keybinding" ),
                                     fallback_keys.at( fallback_action::remove ) )
        },
        {
            "ADD_LOCAL", string_format( _( "[<color_yellow>%c</color>] Add local keybinding" ),
                                        fallback_keys.at( fallback_action::add_local ) )
        },
        {
            "ADD_GLOBAL", string_format( _( "[<color_yellow>%c</color>] Add global keybinding" ),
                                         fallback_keys.at( fallback_action::add_global ) )
        },
        {
            "RESET", string_format( _( "[<color_yellow>%c</color>] Reset keybinding" ),
                                    fallback_keys.at( fallback_action::reset ) )
        } } );
}

cataimgui::bounds keybindings_ui::get_bounds()
{
    return { -1.f, -1.f, float( str_width_to_pixels( width ) ), float( str_height_to_pixels( TERMY ) ) };
}

void keybindings_ui::draw_controls()
{
    scroll_offset = SIZE_MAX;
    size_t legend_idx = 0;
    for( ; legend_idx < 4; legend_idx++ ) {
        cataimgui::draw_colored_text( legend[legend_idx], c_white );
        ImGui::SameLine();
        std::string button_text_no_color = remove_color_tags( buttons[legend_idx].second );
        ImGui::SetCursorPosX( str_width_to_pixels( width ) - ( get_text_width(
                                  button_text_no_color ) +
                              ( ImGui::GetStyle().FramePadding.x * 2 ) + ImGui::GetStyle().ItemSpacing.x ) );
        ImGui::BeginDisabled( status == kb_menu_status::filter );
        action_button( buttons[legend_idx].first, button_text_no_color );
        ImGui::EndDisabled();
    }
    for( ; legend_idx < legend.size(); legend_idx++ ) {
        cataimgui::draw_colored_text( legend[legend_idx], c_white );
    }
    draw_filter( *ctxt, status == kb_menu_status::filter );
    if( last_status != status && status == kb_menu_status::filter ) {
        ImGui::SetKeyboardFocusHere( -1 );
    }
    ImGui::Separator();

    if( last_status != status && status == kb_menu_status::show ) {
        ImGui::SetNextWindowFocus();
    }
    if( ImGui::BeginTable( "KB_KEYS", 2, ImGuiTableFlags_ScrollY ) ) {

        ImGui::TableSetupColumn( "Action Name",
                                 ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort );
        float keys_col_width = str_width_to_pixels( width ) - str_width_to_pixels( TERMX >= 100 ? 62 : 52 );
        ImGui::TableSetupColumn( "Assigned Key(s)",
                                 ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, keys_col_width );
        //ImGui::TableHeadersRow();
        for( size_t i = 0; i < filtered_registered_actions.size(); i++ ) {
            const std::string &action_id = filtered_registered_actions[i];

            bool overwrite_default;
            const action_attributes &attributes = inp_mngr.get_action_attributes( action_id, ctxt->category,
                                                  &overwrite_default );
            bool basic_overwrite_default;
            const action_attributes &basic_attributes = inp_mngr.get_action_attributes( action_id,
                    ctxt->category, &basic_overwrite_default, true );
            bool customized_keybinding = overwrite_default != basic_overwrite_default
                                         || attributes.input_events != basic_attributes.input_events;

            ImGui::TableNextColumn();
            ImGui::Text( " " );
            ImGui::SameLine( 0, 0 );
            char invlet = ' ';
            //if( i < hotkeys.size() ) {
            //    invlet = hotkeys[i];
            if( ImGui::IsItemVisible() ) {
                if( scroll_offset == SIZE_MAX ) {
                    scroll_offset = i;
                }
                if( i >= scroll_offset && ( i - scroll_offset ) < hotkeys.size() ) {
                    invlet = hotkeys[i - scroll_offset];
                }
            }
            std::string key_text;
            if( ( status == kb_menu_status::add_global && overwrite_default )
                || ( status == kb_menu_status::reset && !customized_keybinding )
              ) {
                // We're trying to add a global, but this action has a local
                // defined, so gray out the invlet.
                key_text = colorize( string_format( "%c", invlet ), c_dark_gray );
            } else if( status == kb_menu_status::add || status == kb_menu_status::add_global ||
                       status == kb_menu_status::remove || status == kb_menu_status::reset ) {
                key_text = colorize( string_format( "%c", invlet ), c_light_blue );
            } else if( status == kb_menu_status::execute ) {
                key_text = colorize( string_format( "%c", invlet ), c_white );
            } else {
                key_text = " ";
            }
            nc_color col;
            if( attributes.input_events.empty() ) {
                col = i == size_t( highlight_row_index ) ? h_unbound_key : unbound_key;
            } else if( overwrite_default ) {
                col = i == size_t( highlight_row_index ) ? h_local_key : local_key;
            } else {
                col = i == size_t( highlight_row_index ) ? h_global_key : global_key;
            }
            if( customized_keybinding ) {
                key_text += "*";
            } else {
                key_text += " ";
            }
            key_text += string_format( "%s:", ctxt->get_action_name( action_id ) );
            // Use the entire row, including the assigned-key column, as the hit target.
            const ImVec2 text_pos = ImGui::GetCursorScreenPos();
            ImGui::PushID( static_cast<int>( i ) );
            if( ImGui::Selectable( "##binding_row", false, ImGuiSelectableFlags_SpanAllColumns |
                                   ( status == kb_menu_status::filter ? ImGuiSelectableFlags_Disabled : 0 ),
                                   ImVec2( 0, ImGui::GetTextLineHeight() ) ) ) {
                clicked_row_index = static_cast<int>( i );
            }
            if( ImGui::IsItemHovered() ) {
                highlight_row_index = static_cast<int>( i );
            }
            ImGui::PopID();
            ImGui::SetCursorScreenPos( text_pos );
            cataimgui::draw_colored_text( key_text, col );
            //ImGui::SameLine();
            //ImGui::SetCursorPosX(str_width_to_pixels(TERMX >= 100 ? 62 : 52));
            ImGui::TableNextColumn();
            ImGui::Text( "%s", ctxt->get_desc( action_id ).c_str() );
        }
        ImGui::EndTable();
    }
    last_status = status;

    // spopup.query_string() will call wnoutrefresh( w_help )
    //spopup.text(filter_phrase);
    //spopup.query_string(false, true);
    // Record cursor immediately after spopup drawing
    //ui.record_term_cursor();
}

void keybindings_ui::init()
{
    width = TERMX >= 100 ? 100 : 80;
}

bool input_context::resolve_conflicts( const std::vector<input_event> &events,
                                       const std::string &ignore_action )
{
    // FIND CONFLICTS
    std::map<std::string, std::vector<input_event>> conflicting_actions_events;
    // for events we want to add
    for( const input_event &event : events ) {
        const std::string conflicting_action = get_conflicts( event, ignore_action );
        const bool has_conflicts = !conflicting_action.empty();
        if( has_conflicts ) {
            conflicting_actions_events[conflicting_action].emplace_back( event );
        }
    }
    // HUMAN READABLE
    std::string conflict_list;
    for( const auto &[action, events] : conflicting_actions_events ) {
        conflict_list += action + ": ";
        std::string sep;
        for( const input_event &event : events ) {
            conflict_list += sep + event.long_description();
            sep = ", ";
        }
        conflict_list += "\n";
    }
    // RESOLVE CONFLICTS
    if( !conflicting_actions_events.empty() &&
        !query_yn(
            _( "Conflict.  The following keybinding(s) will be removed from the respective action(s):\n" )
            + conflict_list + "\n"
            + _( "Continue?" ) )
      ) {
        return false;
    }
    for( const auto &action_events : conflicting_actions_events ) {
        for( const input_event &event : action_events.second ) {
            clear_conflicting_keybindings( event, ignore_action );
        }
    }
    return true;
}

bool input_context::action_reset( const std::string &action_id )
{
    // FIND CONFLICTS
    std::vector<input_event> conflicting_events;
    std::array<std::reference_wrapper<const std::string>, 2> contexts = { default_context_id, category };
    for( const std::string &context : contexts ) {
        auto iter_basic = inp_mngr.basic_action_contexts.find( context );
        if( iter_basic == inp_mngr.basic_action_contexts.end() ) {
            continue;
        }
        auto iter_action = iter_basic->second.find( action_id );
        if( iter_action == iter_basic->second.end() ) {
            continue;
        }
        for( const input_event &event : iter_action->second.input_events ) {
            conflicting_events.emplace_back( event );
        }
    }
    if( !resolve_conflicts( conflicting_events, action_id ) ) {
        return false;
    }

    // RESET KEY BINDINGS
    for( const std::string &context : contexts ) {
        // reset -> remove from user created keybindings
        auto iter_cus = inp_mngr.action_contexts.find( context );
        if( iter_cus != inp_mngr.action_contexts.end() ) {
            if( iter_cus->second.find( action_id ) != iter_cus->second.end() ) {
                inp_mngr.remove_input_for_action( action_id, context );
            }
        }

        // reset the original keybindings
        auto iter_def = inp_mngr.basic_action_contexts.find( context );
        if( iter_def == inp_mngr.basic_action_contexts.end() ) {
            continue;
        }
        auto iter_action = iter_def->second.find( action_id );
        if( iter_action == iter_def->second.end() ) {
            continue;
        }
        if( iter_action->second.input_events.empty() ) {
            // special case: reset to an empty local keybinding "Unbound locally!"
            inp_mngr.get_or_create_event_list( action_id, context );
            continue;
        }
        for( const input_event &event : iter_action->second.input_events ) {
            inp_mngr.add_input_for_action( action_id, context, event );
        }
    }
    return true;
}

bool input_context::action_remove( const std::string &name, const std::string &action_id,
                                   bool is_local, bool is_empty )
{
    // We don't want to completely delete a global context entry.
    // Only attempt removal for a local context, or when there's
    // bindings for the default context.
    if( get_option<bool>( "QUERY_KEYBIND_REMOVAL" )
        && !query_yn( is_local && is_empty
                      ? _( "Reset to global bindings for %s?" )
                      : _( "Clear keys for %s?" ), name )
      ) {
        return false;
    }
    // If it's global, reset the global actions.
    std::string category_to_access = is_local ? category : default_context_id;

    // Clear potential conflicts for keys this would uncover
    input_manager::t_action_contexts old_action_contexts( inp_mngr.action_contexts );
    bool uncovered_global = inp_mngr.remove_input_for_action( action_id, category_to_access );
    if( uncovered_global ) {
        const std::vector<input_event> &conflicting_events = inp_mngr.get_or_create_event_list( action_id,
                default_context_id );
        if( !resolve_conflicts( conflicting_events, action_id ) ) {
            inp_mngr.action_contexts.swap( old_action_contexts );
            return false;
        }
    }
    return true;
}

bool input_context::action_add( const std::string &name, const std::string &action_id,
                                bool is_local, kb_menu_status status )
{
    const input_event new_event = query_popup()
                                  .preferred_keyboard_mode( preferred_keyboard_mode )
                                  .message( _( "New key for %s" ), name )
                                  .allow_anykey( true )
                                  .query()
                                  .evt;

    if( !accepts_action_input( action_id, new_event.type ) ) {
        popup_getkey( fp3d_ui::text( "The language shortcut requires a keyboard or gamepad button.",
                                   "语言切换快捷键只能使用键盘或手柄按键。" ) );
        return false;
    }

    if( action_uses_input( action_id, new_event )
        // Allow adding keys already used globally to local bindings
        && ( status == kb_menu_status::add_global || is_local ) ) {
        popup_getkey( _( "This key is already used for %s." ), name );
        return false;
    }

    if( !resolve_conflicts( { new_event }, action_id ) ) {
        return false;
    }

    // We might be adding a local or global action.
    std::string category_to_access = category;
    if( status == kb_menu_status::add_global ) {
        category_to_access = default_context_id;
    }

    inp_mngr.add_input_for_action( action_id, category_to_access, new_event );
    return true;
}

action_id input_context::display_menu( bool permit_execute_action )
{
    action_id action_to_execute = ACTION_NULL;

    input_context ctxt( "HELP_KEYBINDINGS", keyboard_mode::keychar );
    // Keybinding menu actions
    ctxt.register_action( "COORDINATE" );
    ctxt.register_action( "MOUSE_MOVE" );
    ctxt.register_action( "SELECT" );
    ctxt.register_action( "REMOVE" );
    ctxt.register_action( "RESET" );
    ctxt.register_action( "ADD_LOCAL" );
    ctxt.register_action( "ADD_GLOBAL" );
    ctxt.register_action( "TEXT.CLEAR" );
    ctxt.register_action( "TEXT.CONFIRM" );
    ctxt.register_action( "PAGE_UP" );
    ctxt.register_action( "PAGE_DOWN" );
    ctxt.register_action( "END" );
    ctxt.register_action( "HOME" );
    ctxt.register_action( "FILTER" );
    ctxt.register_action( "RESET_FILTER" );
    ctxt.register_action( "TEXT.INPUT_FROM_FILE" );
    if( permit_execute_action ) {
        ctxt.register_action( "EXECUTE" );
    }
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "ANY_INPUT" );

    if( category != "HELP_KEYBINDINGS" ) {
        // avoiding inception!
        ctxt.register_action( "HELP_KEYBINDINGS" );
    }
    ctxt.set_timeout( 50 );

    // has the user changed something?
    bool changed = false;
    // keybindings before the user changed anything.
    input_manager::t_action_contexts old_action_contexts( inp_mngr.action_contexts );
    // copy of registered_actions, but without the ANY_INPUT and COORDINATE, which should not be shown
    std::vector<std::string> org_registered_actions( registered_actions );
    org_registered_actions.erase( std::remove_if( org_registered_actions.begin(),
                                  org_registered_actions.end(),
    []( const std::string & a ) {
        return a == ANY_INPUT || a == COORDINATE;
    } ), org_registered_actions.end() );

    std::string action;
    keybindings_ui kb_menu( permit_execute_action, this );
    kb_menu.filtered_registered_actions = org_registered_actions;
    kb_menu.hotkeys = ctxt.get_available_single_char_hotkeys( display_help_hotkeys );
    kb_menu.init();
    int raw_input_char = 0;
    //const auto redraw = [&]( ui_adaptor & ui ) {
    //};
    //ui.on_redraw( redraw );

    while( true ) {
        kb_menu.highlight_row_index = -1;
        ui_manager::redraw();
        if( kb_menu.clicked_row_index >= 0 ) {
            kb_menu.highlight_row_index = std::exchange( kb_menu.clicked_row_index, -1 );
            if( kb_menu.status == kb_menu_status::show ) {
                kb_menu.status = kb_menu_status::add;
            }
            action = "SELECT";
            raw_input_char = 0;
        } else if( kb_menu.has_button_action() ) {
            action = kb_menu.get_button_action();
            raw_input_char = 0;
        } else {
            action = ctxt.handle_input();
            raw_input_char = ctxt.get_raw_input().get_first_input();
        }
        for( const std::pair<const fallback_action, int> &v : fallback_keys ) {
            if( v.second == raw_input_char ) {
                action.clear();
            }
        }

        kb_menu.filtered_registered_actions = filter_strings_by_phrase( org_registered_actions,
                                              kb_menu.get_filter() );

        // In addition to the modifiable hotkeys, we also check for hardcoded
        // keys, e.g. '+', '-', '=', '.' in order to prevent the user from
        // entering an unrecoverable state.
        if( kb_menu.status == kb_menu_status::filter ) {
            if( action == "QUIT" ) {
                kb_menu.clear_filter();
                kb_menu.status = kb_menu_status::show;
            } else if( action == "TEXT.CONFIRM" ) {
                kb_menu.status = kb_menu_status::show;
            }
        } else if( action == "ADD_LOCAL"
                   || raw_input_char == fallback_keys.at( fallback_action::add_local ) ) {
            if( !kb_menu.filtered_registered_actions.empty() ) {
                kb_menu.status = kb_menu_status::add;
            }
        } else if( action == "ADD_GLOBAL"
                   || raw_input_char == fallback_keys.at( fallback_action::add_global ) ) {
            if( !kb_menu.filtered_registered_actions.empty() ) {
                kb_menu.status = kb_menu_status::add_global;
            }
        } else if( action == "REMOVE"
                   || raw_input_char == fallback_keys.at( fallback_action::remove ) ) {
            if( !kb_menu.filtered_registered_actions.empty() ) {
                kb_menu.status = kb_menu_status::remove;
            }
        } else if( action == "RESET"
                   || raw_input_char == fallback_keys.at( fallback_action::reset ) ) {
            if( !kb_menu.filtered_registered_actions.empty() ) {
                kb_menu.status = kb_menu_status::reset;
            }
        } else if( ( action == "EXECUTE"
                     || raw_input_char == fallback_keys.at( fallback_action::execute ) )
                   && permit_execute_action ) {
            if( !kb_menu.filtered_registered_actions.empty() ) {
                kb_menu.status = kb_menu_status::execute;
            }
        } else if( action == "PAGE_UP" || action == "PAGE_DOWN" || action == "HOME" || action == "END" ) {
            continue; // do nothing - on tiles version for some reason this counts as pressing various alphabet keys
        } else if( action == "TEXT.CLEAR" ) {
            kb_menu.clear_filter();
            kb_menu.filtered_registered_actions = filter_strings_by_phrase( org_registered_actions,
                                                  "" );
        } else if( !kb_menu.get_is_open() ) {
            break;
        } else if( action == "FILTER" ) {
            kb_menu.status = kb_menu_status::filter;
        } else if( action == "RESET_FILTER" ) {
            kb_menu.clear_filter();
        } else if( action == "QUIT" ) {
            if( kb_menu.status != kb_menu_status::show ) {
                kb_menu.status = kb_menu_status::show;
            } else {
                break;
            }
        } else if( action == "HELP_KEYBINDINGS" ) {
            // update available hotkeys in case they've changed
            kb_menu.hotkeys = ctxt.get_available_single_char_hotkeys( display_help_hotkeys );
        } else if( !kb_menu.filtered_registered_actions.empty() &&
                   kb_menu.status != kb_menu_status::show ) {
            size_t action_index = SIZE_MAX;
            if( action == "SELECT" && kb_menu.highlight_row_index != -1 ) {
                action_index = kb_menu.highlight_row_index;
            } else {
                size_t hotkey_index = kb_menu.hotkeys.find_first_of( raw_input_char );
                if( hotkey_index == std::string::npos ) {
                    continue;
                }
                action_index = hotkey_index + kb_menu.scroll_offset;
            }
            if( action_index >= kb_menu.filtered_registered_actions.size() ) {
                continue;
            }
            const std::string &action_id = kb_menu.filtered_registered_actions[action_index];

            // Check if this entry is local or global.
            bool is_local = false;
            const action_attributes &actions = inp_mngr.get_action_attributes( action_id, category, &is_local );
            bool is_empty = actions.input_events.empty();
            const std::string name = get_action_name( action_id );

            // We don't want to completely delete a global context entry.
            // Only attempt removal for a local context, or when there's
            // bindings for the default context.
            if( kb_menu.status == kb_menu_status::remove && ( is_local || !is_empty ) ) {
                changed = action_remove( name, action_id, is_local, is_empty );
            } else if( kb_menu.status == kb_menu_status::reset ) {
                changed = action_reset( action_id );
            } else if( kb_menu.status == kb_menu_status::add_global && is_local ) {
                // Disallow adding global actions to an action that already has a local defined.
                popup( _( "There are already local keybindings defined for this action, please remove them first." ) );
            } else if( kb_menu.status == kb_menu_status::add ||
                       kb_menu.status == kb_menu_status::add_global ) {
                changed = action_add( name, action_id, is_local, kb_menu.status );
            } else if( kb_menu.status == kb_menu_status::execute && permit_execute_action ) {
                action_to_execute = look_up_action( action_id );
                break;
            }
            kb_menu.status = kb_menu_status::show;
        }
    }

    if( changed && query_yn( _( "Save changes?" ) ) ) {
        try {
            inp_mngr.save();
        } catch( std::exception &err ) {
            popup( _( "saving keybindings failed: %s" ), err.what() );
        }
    } else if( changed ) {
        inp_mngr.action_contexts.swap( old_action_contexts );
    }

    return action_to_execute;
}

input_event input_context::get_raw_input()
{
    return next_action;
}

#if defined(TUI)
// Also specify that we don't have a gamepad plugged in.
bool gamepad_available()
{
    return false;
}

std::optional<tripoint_bub_ms> input_context::get_coordinates( const catacurses::window
        &capture_win, const point &offset, const bool center_cursor ) const
{
    if( !coordinate_input_received ) {
        return std::nullopt;
    }
    const point view_size( getmaxx( capture_win ), getmaxy( capture_win ) );
    const point win_min( getbegx( capture_win ),
                         getbegy( capture_win ) );
    const half_open_rectangle<point> win_bounds( win_min, win_min + view_size );
    if( !win_bounds.contains( coordinate ) ) {
        return std::nullopt;
    }

    point p = coordinate + offset;
    // If no offset is specified, account for the window location
    if( offset == point::zero ) {
        p -= win_min;
    }
    // Some windows (notably the overmap) want 0,0 to be the center of the screen
    if( center_cursor ) {
        p -= view_size / 2;
    }
    return tripoint_bub_ms( p.x, p.y, get_map().get_abs_sub().z() );
}
#endif

std::optional<tripoint_rel_omt> input_context::get_coordinates_rel_omt( const catacurses::window
        &capture_win, const point &offset, const bool center_cursor ) const
{
    // Sometimes off by one with tiles but I think that's due to the centre changing with zoom level + tileset size so I don't think it can be easily fixed here
    const std::optional<tripoint_bub_ms> p = get_coordinates( capture_win, offset, center_cursor );
    if( p ) {
        return tripoint_rel_omt( p->raw() );
    }
    return std::nullopt;
}

std::optional<point> input_context::get_coordinates_text( const catacurses::window
        &capture_win ) const
{
#if !defined( TILES )
    std::optional<tripoint_bub_ms> coord3d = get_coordinates( capture_win );
    if( coord3d.has_value() ) {
        return coord3d->xy().raw();
    } else {
        return std::nullopt;
    }
#else
    if( !coordinate_input_received ) {
        return std::nullopt;
    }
    const window_dimensions dim = get_window_dimensions( capture_win );
    const int &fw = dim.scaled_font_size.x;
    const int &fh = dim.scaled_font_size.y;
    const point &win_min = dim.window_pos_pixel;
    const point screen_pos = coordinate - win_min;
    const point selected( divide_round_down( screen_pos.x, fw ),
                          divide_round_down( screen_pos.y, fh ) );
    return selected;
#endif
}

std::string input_context::get_action_name( const std::string &action_id ) const
{
    // 1) Check action name overrides specific to this input_context
    const auto action_name_override =
        action_name_overrides.find( action_id );
    if( action_name_override != action_name_overrides.end() ) {
        return action_name_override->second.translated();
    }

    // 2) Check if the hotkey has a name
    const action_attributes &attributes = inp_mngr.get_action_attributes( action_id, category, nullptr,
                                          true );
    if( !attributes.name.empty() && attributes.name.translated() != action_id ) {
        return attributes.name.translated();
    }

    // 3) If the hotkey has no name, the user has created a local hotkey in
    // this context that is masking the global hotkey. Fallback to the global
    // hotkey's name.
    const action_attributes &default_attributes = inp_mngr.get_action_attributes( action_id,
            default_context_id, nullptr, true );
    if( !default_attributes.name.empty() && default_attributes.name.translated() != action_id ) {
        return default_attributes.name.translated();
    }

    // Modern actions may be registered before they have any bindings in the default context.
    if( action_id == "FP3D_INTERACT" ) {
        return fp3d_ui::text( "Interact", "交互" );
    }
    if( action_id == "FP3D_INTERACT_LONG" ) {
        return fp3d_ui::text( "Hold to Open Interaction Menu", "长按打开交互菜单" );
    }
    if( action_id == "FP3D_PICKUP" ) {
        return fp3d_ui::text( "Pick Up", "拾取" );
    }
    if( action_id == "FP3D_PICKUP_LONG" ) {
        return fp3d_ui::text( "Hold to Open Nearby Items", "长按打开附近物品" );
    }
    if( action_id == "FP3D_ATTACK" ) {
        return fp3d_ui::text( "Attack", "攻击" );
    }
    if( action_id == "FP3D_AIM" ) {
        return fp3d_ui::text( "Aim", "瞄准" );
    }
    if( action_id == "FP3D_PANEL" ) {
        return fp3d_ui::text( "Survival Menu", "生存菜单" );
    }
    if( action_id == "FP3D_MAP" ) {
        return fp3d_ui::text( "Map", "地图" );
    }
    if( action_id == "FP3D_ACTIONS" ) {
        return fp3d_ui::text( "Quick Actions", "快捷行动" );
    }
    if( action_id == "FP3D_VEHICLE_DEVICES" ) {
        return fp3d_ui::text( "Vehicle Devices", "载具设备" );
    }
    if( action_id == "FP3D_SLOT_NEXT" ) {
        return fp3d_ui::text( "Next Hotbar Slot", "下一个快捷栏" );
    }
    if( action_id == "FP3D_SLOT_PREV" ) {
        return fp3d_ui::text( "Previous Hotbar Slot", "上一个快捷栏" );
    }
    if( action_id.size() == 11 && action_id.rfind( "FP3D_SLOT_", 0 ) == 0 &&
        action_id.back() >= '1' && action_id.back() <= '8' ) {
        return string_format( fp3d_ui::text( "Hotbar Slot %c", "快捷栏 %c" ), action_id.back() );
    }
    return action_id;
}

// (Press X (or Y)|Try) to Z
std::string input_context::press_x( const std::string &action_id ) const
{
    return press_x( action_id, _( "Press " ), "", _( "Try" ) );
}

std::string input_context::press_x( const std::string &action_id, const std::string &key_bound,
                                    const std::string &key_unbound ) const
{
    return press_x( action_id, key_bound, "", key_unbound );
}

// TODO: merge this with input_context::get_desc
std::string input_context::press_x( const std::string &action_id,
                                    const std::string &key_bound_pre,
                                    const std::string &key_bound_suf, const std::string &key_unbound ) const
{
    if( action_id == "ANY_INPUT" ) {
        return _( "any key" );
    }
    if( action_id == "COORDINATE" ) {
        return _( "mouse movement" );
    }
    input_manager::t_input_event_list events = inp_mngr.get_input_for_action( action_id, category );
    events.erase( std::remove_if( events.begin(), events.end(), [this]( const input_event & evt ) {
        return !is_event_type_enabled( evt.type );
    } ), events.end() );
    if( events.empty() ) {
        return key_unbound;
    }
    const std::string separator = _( " or " );
    std::string keyed = key_bound_pre;
    for( size_t j = 0; j < events.size(); j++ ) {
        keyed += events[j].long_description();

        if( j + 1 < events.size() ) {
            keyed += separator;
        }
    }
    keyed += key_bound_suf;
    return keyed;
}

void input_context::set_iso( bool mode )
{
    iso_mode = mode;
}

std::vector<std::string> input_context::filter_strings_by_phrase(
    const std::vector<std::string> &strings, std::string_view phrase ) const
{
    std::vector<std::string> filtered_strings;

    for( const std::string &str : strings ) {
        if( lcmatch( remove_color_tags( get_action_name( str ) ), phrase ) ) {
            filtered_strings.push_back( str );
        }
    }

    return filtered_strings;
}

void input_context::set_edittext( const std::string &s )
{
    edittext = s;
}

std::string input_context::get_edittext()
{
    return edittext;
}

void input_context::set_timeout( int val )
{
    timeout = val;
}

void input_context::reset_timeout()
{
    timeout = -1;
}

bool input_context::is_event_type_enabled( const input_event_t type ) const
{
    switch( type ) {
        case input_event_t::error:
            return false;
        case input_event_t::timeout:
            return true;
        case input_event_t::keyboard_char:
            return input_manager::actual_keyboard_mode( preferred_keyboard_mode ) == keyboard_mode::keychar;
        case input_event_t::keyboard_code:
            return input_manager::actual_keyboard_mode( preferred_keyboard_mode ) == keyboard_mode::keycode;
        case input_event_t::gamepad:
            return gamepad_available();
        case input_event_t::mouse:
            return true;
    }
    return true;
}

bool input_context::is_registered_action( const std::string &action_name ) const
{
    return std::find( registered_actions.begin(), registered_actions.end(),
                      action_name ) != registered_actions.end();
}

input_event input_context::first_unassigned_hotkey( const hotkey_queue &queue ) const
{
    input_event ret = queue.first( *this );
    while( ret.type != input_event_t::error
           && &input_to_action( ret ) != &CATA_ERROR ) {
        ret = queue.next( ret );
    }
    return ret;
}

input_event input_context::next_unassigned_hotkey( const hotkey_queue &queue,
        const input_event &prev ) const
{
    input_event ret = prev;
    do {
        ret = queue.next( ret );
    } while( ret.type != input_event_t::error
             && &input_to_action( ret ) != &CATA_ERROR );
    return ret;
}

input_event hotkey_queue::first( const input_context &ctxt ) const
{
    if( ctxt.is_event_type_enabled( input_event_t::keyboard_code ) ) {
        if( !codes_keycode.empty() && !modifiers_keycode.empty() ) {
            return input_event( modifiers_keycode[0], codes_keycode[0], input_event_t::keyboard_code );
        } else {
            return input_event();
        }
    } else {
        if( !codes_keychar.empty() ) {
            return input_event( codes_keychar[0], input_event_t::keyboard_char );
        } else {
            return input_event();
        }
    }
}

input_event hotkey_queue::next( const input_event &prev ) const
{
    switch( prev.type ) {
        default:
            return input_event();
        case input_event_t::keyboard_code: {
            if( prev.sequence.size() != 1 ) {
                return input_event();
            }
            const auto code_it = std::find( codes_keycode.begin(), codes_keycode.end(),
                                            prev.get_first_input() );
            const auto mod_it = std::find( modifiers_keycode.begin(), modifiers_keycode.end(), prev.modifiers );
            if( code_it == codes_keycode.end() || mod_it == modifiers_keycode.end() ) {
                return input_event();
            }
            if( std::next( code_it ) != codes_keycode.end() ) {
                return input_event( prev.modifiers, *std::next( code_it ), prev.type );
            } else if( std::next( mod_it ) != modifiers_keycode.end() ) {
                return input_event( *std::next( mod_it ), codes_keycode[0], prev.type );
            } else {
                return input_event();
            }
            break;
        }
        case input_event_t::keyboard_char: {
            if( prev.sequence.size() != 1 ) {
                return input_event();
            }
            const auto code_it = std::find( codes_keychar.begin(), codes_keychar.end(),
                                            prev.get_first_input() );
            if( code_it == codes_keychar.end() ) {
                return input_event();
            }
            if( std::next( code_it ) != codes_keychar.end() ) {
                return input_event( *std::next( code_it ), prev.type );
            } else {
                return input_event();
            }
            break;
        }
    }
}

const hotkey_queue &hotkey_queue::alphabets()
{
    // NOTE: if you want to add any parameters to this function, remove the static
    // modifier of `queue` and return by value instead of by reference.
    // NOTE: Removal of conflicting keys is handled by `input_context::next_unassigned_key`.
    static std::unique_ptr<hotkey_queue> queue;
    if( !queue ) {
        queue = std::make_unique<hotkey_queue>();
        for( int ch = 'a'; ch <= 'z'; ++ch ) {
            queue->codes_keycode.emplace_back( ch );
            queue->codes_keychar.emplace_back( ch );
        }
        for( int ch = 'A'; ch <= 'Z'; ++ch ) {
            queue->codes_keychar.emplace_back( ch );
        }
        queue->modifiers_keycode.emplace_back();
        queue->modifiers_keycode.emplace_back( std::set<keymod_t>( { keymod_t::shift } ) );
    }
    return *queue;
}

const hotkey_queue &hotkey_queue::alpha_digits()
{
    // NOTE: if you want to add any parameters to this function, remove the static
    // modifier of `queue` and return by value instead of by reference.
    // NOTE: Removal of conflicting keys is handled by `input_context::next_unassigned_key`.
    static std::unique_ptr<hotkey_queue> queue;
    if( !queue ) {
        queue = std::make_unique<hotkey_queue>();
        for( int ch = '1'; ch <= '9'; ++ch ) {
            queue->codes_keycode.emplace_back( ch );
            queue->codes_keychar.emplace_back( ch );
        }
        queue->codes_keycode.emplace_back( '0' );
        queue->codes_keychar.emplace_back( '0' );
        for( int ch = 'a'; ch <= 'z'; ++ch ) {
            queue->codes_keycode.emplace_back( ch );
            queue->codes_keychar.emplace_back( ch );
        }
        for( int ch = 'A'; ch <= 'Z'; ++ch ) {
            queue->codes_keychar.emplace_back( ch );
        }
        queue->modifiers_keycode.emplace_back();
        queue->modifiers_keycode.emplace_back( std::set<keymod_t>( { keymod_t::shift } ) );
    }
    return *queue;
}
