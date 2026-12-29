#include "fp3d_room_chat.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cmath>
#include <random>
#include <deque>
#include <map>
#include <set>
#include <sstream>

#include "catacharset.h"
#include "avatar.h"
#include "wcwidth.h"
#include "fp3d_multiplayer.h"
#include "fp3d_ui_language.h"
#include "json.h"
#include "json_loader.h"

namespace fp3d_multiplayer::chat
{
namespace
{
using clock_type = std::chrono::steady_clock;
struct message {
    std::string text;
    clock_type::time_point received;
};
struct room_chat {
    std::string host;
    std::string draft;
    std::string composition;
    bool enabled = false;
    bool editing = false;
    bool latest_pressed = false;
    std::weak_ptr<void> panel;
    int scroll = 0;
    struct speaker {
        std::uint64_t entity;
        clock_type::time_point ready{};
    };
    std::map<std::string, speaker> peers;
    std::deque<std::string> history;
    std::deque<host_command> commands;
    std::vector<line> wrapped;
    int columns = 0;
    int visible = 5;
    std::vector<player_row> roster;
    // Host-only session state. Neither stable ID is part of the public roster.
    std::map<std::string, std::string> disconnected;
    std::set<std::string> awaiting_respawn;
    std::map<std::uint64_t, message> speech;
    clock_type::time_point next_send{};
};
room_chat state;

void wrap( std::vector<line> &result, const std::string &text, int columns );

void append( const std::string &time, const std::string &name, const std::string &text )
{
    state.history.push_back( time.empty() && name.empty() ? text : time + "  " + name + "  " + text );
    if( state.columns > 0 ) {
        const int before = static_cast<int>( state.wrapped.size() );
        wrap( state.wrapped, state.history.back(), state.columns );
        // Keep the same lines in view while reading older messages.
        if( state.scroll > 0 ) {
            state.scroll += static_cast<int>( state.wrapped.size() ) - before;
        }
    }
    if( state.history.size() > 150 ) {
        state.history.pop_front();
        state.columns = 0;
    }
}

void broadcast( const std::string &name, const std::string &text, std::uint64_t entity )
{
    const auto now = std::time( nullptr );
    char stamp[8] = {};
    if( const auto *local = std::localtime( &now ) ) {
        std::strftime( stamp, sizeof( stamp ), "%H:%M", local );
    }
    append( stamp, name, text );
    if( entity ) {
        state.speech[entity] = { text, clock_type::now() };
    }
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_object();
    out.member( "spoken", entity != 0 );
    if( entity ) {
        out.member( "entity", entity );
    }
    out.member( "time", stamp );
    out.member( "name", name );
    out.member( "text", text );
    out.end_object();
    for( const auto &entry : state.peers ) {
        send_message( entry.first, fp3d_net::kind::chat, buffer.str() );
    }
}

void wrap( std::vector<line> &result, const std::string &text, int columns )
{
    const char *start = text.data();
    int remaining = static_cast<int>( text.size() );
    std::string current;
    int used = 0;
    while( remaining > 0 ) {
        const auto code = UTF8_getch( &start, &remaining );
        const int width = std::max( 0, mk_wcwidth( code ) );
        if( used > 0 && used + width > columns ) {
            result.push_back( { current } );
            current.clear();
            used = 0;
        }
        current += utf32_to_utf8( code );
        used += width;
    }
    result.push_back( { current } );
}
}

std::string bubble( std::uint64_t entity )
{
    const auto found = state.speech.find( entity );
    return found != state.speech.end() &&
           clock_type::now() - found->second.received < std::chrono::seconds( 6 ) ?
           found->second.text : std::string();
}

const std::vector<player_row> &players()
{
    return state.roster;
}

void assign_colors( std::vector<player_row> &rows )
{
    // Cosmetic randomness must never advance the world's simulation RNG.
    std::array<int, 10> colors = { 0x3997ff, 0xff7566, 0x44da90, 0xffcf43, 0xc593ff,
                                   0x46d9ef, 0xff80c5, 0xff9d40, 0xbcf555, 0xf0f3ff };
    static_assert( colors.size() >= fp3d_net::max_members, "Every player needs a marker color" );
    const auto free = std::remove_if( colors.begin(), colors.end(), [&]( int color ) {
        return std::any_of( rows.begin(), rows.end(), [&]( const player_row &p ) {
            return p.color == color;
        } );
    } );
    if( std::none_of( rows.begin(), rows.end(), []( const auto &p ) { return !p.color; } ) ) {
        return;
    }
    static std::mt19937 engine( std::random_device{}() );
    std::shuffle( colors.begin(), free, engine );
    auto next = colors.begin();
    for( auto &row : rows ) {
        if( !row.color && next != free ) {
            row.color = *next++;
        }
    }
}

std::array<float, 2> screen_direction( const player_row &row, float heading )
{
    const float yaw = heading * 0.01745329252f;
    const float x = row.east * std::cos( yaw ) + row.south * std::sin( yaw );
    const float y = row.south * std::cos( yaw ) - row.east * std::sin( yaw );
    const float length = std::hypot( x, y );
    if( length < 0.001f ) {
        return { 0.f, row.floors > 0 ? -1.f : row.floors < 0 ? 1.f : 0.f };
    }
    return { x / length, y / length };
}

void publish_players( std::vector<player_row> rows )
{
    state.roster = std::move( rows );
}

std::string encode_players( const std::vector<player_row> &rows )
{
    std::ostringstream stream;
    JsonOut out( stream );
    out.start_array();
    for( const auto &row : rows ) {
        out.start_array();
        out.write( row.name );
        out.write( row.host );
        out.write( row.self );
        out.write( static_cast<int>( row.status ) );
        out.write( row.ping );
        if( row.color ) {
            out.write( row.color );
            if( row.trackable() ) {
                out.write( row.entity );
                out.write( row.east );
                out.write( row.south );
                out.write( row.floors );
            }
        }
        out.end_array();
    }
    out.end_array();
    return stream.str();
}

bool receive_players( const std::string &payload )
{
    std::vector<player_row> rows;
    int selves = 0;
    try {
        const auto list = json_loader::from_string( payload ).get_array();
        for( const JsonArray row : list ) {
            if( ( row.size() != 5 && row.size() != 6 && row.size() != 10 ) ||
                rows.size() >= fp3d_net::max_members || row[1].get_bool() != rows.empty() ) {
                return false;
            }
            const int status = row.get_int( 3 );
            const auto name = row.get_string( 0 );
            if( status < 0 || status > static_cast<int>( presence::reconnecting ) ||
                name.size() > 96 || !valid_text( name ) ) {
                return false;
            }
            selves += row[2].get_bool();
            rows.push_back( { name, row[1].get_bool(), row[2].get_bool(),
                              static_cast<presence>( status ), row.get_int( 4 ) } );
            auto &player = rows.back();
            if( row.size() >= 6 ) {
                player.color = row.get_int( 5 );
                if( player.color <= 0 || player.color > 0xffffff ) {
                    return false;
                }
            }
            if( row.size() == 10 ) {
                player.entity = row[6].get_uint64();
                player.east = row.get_float( 7 );
                player.south = row.get_float( 8 );
                player.floors = row.get_int( 9 );
                if( !player.trackable() || !std::isfinite( player.east ) || !std::isfinite( player.south ) ||
                    std::abs( player.east ) > 1.e9f || std::abs( player.south ) > 1.e9f ||
                    player.floors < -64 || player.floors > 64 ) {
                    return false;
                }
            }
        }
    } catch( const std::exception & ) {
        return false;
    }
    if( selves != 1 || rows.front().self ) {
        return false;
    }
    publish_players( std::move( rows ) );
    return true;
}

bool active()
{
    return state.enabled;
}

bool typing()
{
    return state.editing;
}

bool reading_history()
{
    return state.scroll > 0;
}

void latest()
{
    state.scroll = 0;
}

void scroll_history( int rows )
{
    const int limit = std::max( 0, static_cast<int>( state.wrapped.size() ) - state.visible );
    state.scroll = std::clamp( state.scroll + rows, 0, limit );
}

bool empty_draft()
{
    return state.draft.empty() && state.composition.empty();
}

void clear()
{
    state = {};
}

std::deque<std::string> take_history()
{
    auto history = std::move( state.history );
    clear();
    return history;
}

void begin( const std::string &host_connection, std::deque<std::string> history )
{
    clear();
    state.history = std::move( history );
    state.enabled = true;
    state.host = host_connection;
}

void add( const std::string &key, std::uint64_t entity )
{
    state.peers[key] = { entity };
}

void remove( const std::string &key )
{
    if( const auto it = state.peers.find( key ); it != state.peers.end() ) {
        state.speech.erase( it->second.entity );
        state.peers.erase( it );
    }
}

bool valid_text( const std::string &text )
{
    if( text.empty() || text.size() > 768 ) {
        return false;
    }
    int remaining = static_cast<int>( text.size() );
    const char *next = text.data();
    int count = 0;
    bool content = false;
    while( remaining > 0 ) {
        const auto code = UTF8_getch( &next, &remaining );
        if( code < 32 || code == 127 || code == UNKNOWN_UNICODE || ++count > 192 ||
            ( code >= 0x202a && code <= 0x202e ) || code == 0x2028 || code == 0x2029 ) {
            return false;
        }
        content |= code != ' ';
    }
    return content;
}

bool returning( const std::string &owner )
{
    return state.disconnected.count( owner ) != 0;
}

void joined( const std::string &owner, const std::string &character, const std::string &nickname )
{
    const auto last = state.disconnected.find( owner );
    const bool resumed = last != state.disconnected.end() && last->second == character;
    if( last != state.disconnected.end() ) {
        state.disconnected.erase( last );
    }
    if( !resumed ) {
        state.awaiting_respawn.erase( owner );
    }
    broadcast( fp3d_ui::text( "System", "系统" ), nickname +
               ( resumed ? fp3d_ui::text( " reconnected", " 已重新连接" ) :
                 fp3d_ui::text( " joined", " 加入游戏" ) ), 0 );
}

void departed( const std::string &owner, const std::string &character, const std::string &nickname )
{
    state.disconnected[owner] = character;
    broadcast( fp3d_ui::text( "System", "系统" ), nickname +
               fp3d_ui::text( " disconnected", " 已断开连接" ), 0 );
}

void observe_life( const std::string &owner, const std::string &nickname, bool dead )
{
    if( dead ? state.awaiting_respawn.insert( owner ).second : state.awaiting_respawn.erase( owner ) != 0 ) {
        broadcast( fp3d_ui::text( "System", "系统" ), nickname +
                   ( dead ? fp3d_ui::text( " died", " 已死亡" ) : fp3d_ui::text( " respawned", " 已重生" ) ), 0 );
    }
}

static std::string command_verb( const std::string &text )
{
    const size_t first = text.find_first_not_of( ' ' );
    if( first == std::string::npos || text[first] != '/' ) {
        return {};
    }
    const auto verb = text.substr( first, text.find( ' ', first ) - first );
    return verb == "/tp" || verb == "/kick" || verb == "/kill" || verb == "/setspawn" ?
           verb : std::string();
}

std::optional<host_command> parse_command( const std::string &text, const fp3d_eos::lobby_view &room )
{
    const auto verb = command_verb( text );
    if( verb.empty() ) {
        return std::nullopt;
    }
    using action = host_command::action;
    host_command result;
    if( !room.host || room.members.empty() || !room.members.front().host ||
        !room.members.front().self ) {
        result.error = fp3d_ui::text( "Only the host can use this command.", "仅房主可使用此指令。" );
        return result;
    }
    const auto args = text.substr( text.find_first_not_of( ' ' ) + verb.size() );
    if( verb == "/setspawn" ) {
        if( args.find_first_not_of( ' ' ) != std::string::npos ) {
            result.error = fp3d_ui::text( "Usage: /setspawn", "用法：/setspawn" );
        } else {
            result.kind = action::set_spawn;
            result.source = room.members.front().connection_id;
        }
        return result;
    }
    if( verb == "/kick" ) {
        result.kind = action::kick;
    } else if( verb == "/kill" ) {
        result.kind = action::kill;
    }
    if( args.find_first_not_of( ' ' ) == std::string::npos ) {
        if( result.kind == action::kill ) {
            result.error = fp3d_ui::text( "Usage: /kill name", "用法：/kill 玩家名" );
        } else if( result.kind == action::kick ) {
            result.error = fp3d_ui::text( "Usage: /kick name", "用法：/kick 玩家名" );
        } else {
            result.error = fp3d_ui::text( "Usage: /tp [from] to", "用法：/tp 玩家名 或 /tp 玩家名A 玩家名B" );
        }
        return result;
    }
    // Try whole nicknames before assuming a space separates two players.
    // Ambiguity (including duplicate nicknames) must never select a player.
    const auto matches = []( const std::string &arg, const std::string &name ) {
        const size_t first = arg.find_first_not_of( ' ' );
        if( first == std::string::npos || name.empty() ) {
            return false;
        }
        const auto value = arg.substr( first, arg.find_last_not_of( ' ' ) - first + 1 );
        return value == name || value == "\"" + name + "\"";
    };
    using member = fp3d_eos::member;
    std::vector<std::pair<const member *, const member *>> choices;
    for( const auto &to : room.members ) {
        if( matches( args, to.name ) ) {
            choices.emplace_back( &room.members.front(), &to );
        }
    }
    if( result.kind == action::teleport ) {
        for( size_t i = 1; i < args.size(); ++i ) {
            if( args[i] != ' ' || args[i - 1] == ' ' ) {
                continue;
            }
            for( const auto &from : room.members ) {
                if( matches( args.substr( 0, i ), from.name ) ) {
                    for( const auto &to : room.members ) {
                        if( matches( args.substr( i + 1 ), to.name ) ) {
                            choices.emplace_back( &from, &to );
                        }
                    }
                }
            }
        }
    }
    if( choices.empty() ) {
        result.error = fp3d_ui::text( "Player not found. Check the room nickname.", "未找到玩家，请核对联机昵称。" );
    } else if( choices.size() != 1 ) {
        result.error = fp3d_ui::text( "Ambiguous names. Quote names with spaces or use distinct nicknames.",
                                      "昵称有歧义。含空格的名字请加英文双引号，重名请先改名。" );
    } else {
        const auto [from, to] = choices.front();
        if( result.kind == action::kick && ( to->host || to->self ) ) {
            result.error = fp3d_ui::text( "You cannot kick the host.", "不能踢出房主。" );
        } else if( result.kind == action::teleport && from == to ) {
            result.error = fp3d_ui::text( "Choose two different players.", "不能传送到自己身边。" );
        } else if( from->connection_id.empty() || to->connection_id.empty() ) {
            result.error = fp3d_ui::text( "Player is not connected.", "玩家尚未连接。" );
        } else {
            result.source = from->connection_id;
            result.destination = to->connection_id;
        }
    }
    return result;
}

void notice( const std::string &text )
{
    if( active() ) {
        append( "", fp3d_ui::text( "System", "系统" ), text );
    }
}

std::optional<host_command> take_command()
{
    if( state.commands.empty() || !state.host.empty() ) {
        return std::nullopt;
    }
    auto command = std::move( state.commands.front() );
    state.commands.pop_front();
    return command;
}

void accept( const std::string &connection, const std::string &payload )
{
    if( !active() || payload.size() > 2048 ) {
        return;
    }
    if( state.host.empty() ) {
        // Incoming packets are chat only. Never feed them to host dispatch,
        // even if an older client sends a command verb as ordinary chat.
        if( !command_verb( payload ).empty() ) {
            return;
        }
        auto it = state.peers.find( connection );
        const auto now = clock_type::now();
        if( it != state.peers.end() && now >= it->second.ready && valid_text( payload ) ) {
            for( const auto &member : view().members ) {
                if( member.connection_id == connection && !member.host ) {
                    it->second.ready = now + std::chrono::milliseconds( 500 );
                    broadcast( member.name, payload, it->second.entity );
                    return;
                }
            }
        }
    } else if( state.host == connection ) {
        try {
            const auto obj = json_loader::from_string( payload ).get_object();
            const auto text = obj.get_string( "text" );
            const auto name = obj.get_string( "name" );
            const auto stamp = obj.get_string( "time" );
            if( valid_text( text ) && valid_text( name ) && name.size() <= 96 &&
                stamp.size() == 5 && stamp[2] == ':' && valid_text( stamp ) ) {
                append( stamp, name, text );
                if( obj.get_bool( "spoken", false ) && obj.has_member( "entity" ) ) {
                    const auto entity = obj.get_member( "entity" ).get_uint64();
                    const auto now = clock_type::now();
                    for( auto it = state.speech.begin(); it != state.speech.end(); ) {
                        if( now - it->second.received >= std::chrono::seconds( 6 ) ) {
                            it = state.speech.erase( it );
                        } else {
                            ++it;
                        }
                    }
                    if( entity && state.speech.size() < 128 ) {
                        state.speech[entity] = { text, now };
                    }
                }
            }
        } catch( const std::exception & ) {
            return;
        }
    }
}

void block_input_while_open( const std::shared_ptr<void> &panel )
{
    state.panel = panel;
}

bool input( const SDL_Event &event, pointer_target hit )
{
    if( !active() || !state.panel.expired() ) {
        return false;
    }
    if( event.type == SDL_EVENT_WINDOW_FOCUS_LOST ) {
        state.latest_pressed = false;
        state.editing = false;
        state.composition.clear();
        state.scroll = 0;
        return false;
    }
    if( event.type == SDL_EVENT_MOUSE_WHEEL && hit != pointer_target::outside ) {
        const float amount = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ?
                             -event.wheel.y : event.wheel.y;
        if( amount != 0 ) {
            scroll_history( amount > 0 ? 1 : -1 );
        }
        return true;
    }
    if( event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT &&
        hit == pointer_target::latest && reading_history() ) {
        state.latest_pressed = true;
        latest();
        return true;
    }
    if( event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT &&
        state.latest_pressed ) {
        state.latest_pressed = false;
        return true;
    }
    if( event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
        ( event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER ) ) {
        if( !typing() ) {
            state.editing = true;
        } else if( state.composition.empty() ) {
            const auto now = clock_type::now();
            // Help is local, even for guests. Never send a speech bubble or enqueue a command.
            const auto first = state.draft.find_first_not_of( ' ' );
            if( first != std::string::npos && state.draft.compare( first,
                    state.draft.find_last_not_of( ' ' ) - first + 1, "/help" ) == 0 ) {
                using fp3d_ui::text;
                notice( text( "Host commands", "房主指令（仅房主可执行）" ) );
                append( "", "", text( "/tp name  Teleport to player", "/tp 玩家  传送到玩家身边" ) );
                append( "", "", text( "/tp A B  Move A near B", "/tp A B  把 A 传送到 B 身边" ) );
                append( "", "", text( "/kick name  Remove player", "/kick 玩家  踢出房间" ) );
                append( "", "", text( "/setspawn  Set world spawn here", "/setspawn  设此处为世界重生点" ) );
                append( "", "", text( "/kill name  Kill player immediately", "/kill 玩家名  立即杀死玩家" ) );
                state.editing = false;
                state.draft.clear();
                latest();
                return true;
            }
            if( state.draft.empty() ) {
                state.editing = false;
                latest();
                return true;
            }
            if( !valid_text( state.draft ) || now < state.next_send ) {
                return true;
            }
            if( auto command = parse_command( state.draft, view() ) ) {
                if( !state.host.empty() || session_phase() != phase::hosting ) {
                    notice( fp3d_ui::text( "Only the host can use this command.", "仅房主可使用此指令。" ) );
                } else if( !command->error.empty() ) {
                    notice( command->error );
                } else if( state.commands.size() < 8 ) {
                    state.commands.push_back( std::move( *command ) );
                } else {
                    notice( fp3d_ui::text( "Please wait for pending commands.", "请等待上一批指令执行完毕。" ) );
                }
            } else if( state.host.empty() ) {
                broadcast( host_identity().name, state.draft, get_avatar().realtime_entity_id() );
            } else if( !send_message( state.host, fp3d_net::kind::chat, state.draft ) ) {
                return true;
            }
            state.next_send = now + std::chrono::milliseconds( 500 );
            state.editing = false;
            state.draft.clear();
            state.scroll = 0;
        }
        return true;
    }
    if( !typing() ) {
        return false;
    }
    switch( event.type ) {
        case SDL_EVENT_TEXT_EDITING:
            state.composition = event.edit.text ? event.edit.text : "";
            return true;
        case SDL_EVENT_TEXT_INPUT: {
            state.composition.clear();
            const auto next = state.draft + ( event.text.text ? event.text.text : "" );
            if( valid_text( next ) ) {
                state.draft = next;
            }
            return true;
        }
        case SDL_EVENT_KEY_DOWN:
            if( event.key.key == SDLK_ESCAPE ) {
                state.editing = false;
                state.draft.clear();
                state.composition.clear();
                state.scroll = 0;
            } else if( event.key.key == SDLK_BACKSPACE && !state.draft.empty() && state.composition.empty() ) {
                auto i = state.draft.size() - 1;
                while( i && ( static_cast<unsigned char>( state.draft[i] ) & 0xc0 ) == 0x80 ) {
                    --i;
                }
                state.draft.resize( i );
            }
            return true;
        case SDL_EVENT_MOUSE_WHEEL:
            // The HUD performs scaled hit testing before routing wheel events.
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_MOTION:
            return true;
        default:
            return false;
    }
}

std::vector<line> lines( int columns, int history_rows )
{
    // Speech bubbles expire independently. Room history lasts until clear().
    columns = std::max( 1, columns );
    if( state.columns != columns ) {
        state.columns = columns;
        state.wrapped.clear();
        for( const auto &text : state.history ) {
            wrap( state.wrapped, text, columns );
        }
    }
    std::vector<line> draft;
    if( typing() ) {
        wrap( draft, "> " + state.draft + state.composition + "_",
              reading_history() ? std::max( 1, columns - 4 ) : columns );
    }
    const int draft_rows = std::min( std::max( 1, history_rows ), static_cast<int>( draft.size() ) );
    state.visible = std::max( 1, history_rows - std::max( 0, draft_rows - 1 ) );
    const int total = static_cast<int>( state.wrapped.size() );
    state.scroll = std::min( state.scroll, std::max( 0, total - state.visible ) );
    const int end = total - state.scroll;
    std::vector<line> result( state.wrapped.begin() + std::max( 0, end - state.visible ),
                              state.wrapped.begin() + end );
    result.insert( result.end(), draft.end() - draft_rows, draft.end() );
    return result;
}
}
