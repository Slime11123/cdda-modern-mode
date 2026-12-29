#pragma once

#include <array>
#include <deque>
#include <string>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

union SDL_Event;

namespace fp3d_eos
{
struct lobby_view;
}

namespace fp3d_multiplayer::chat
{
enum class presence { waiting, creating, loading, online, asleep, respawn, reconnecting };
struct player_row {
    std::string name;
    bool host;
    bool self;
    presence status;
    int ping;
    int color = 0;
    std::uint64_t entity = 0;
    float east = 0;
    float south = 0;
    int floors = 0;
    bool trackable() const {
        return entity && !self && color && ( status == presence::online || status == presence::asleep );
    }
};
std::array<float, 2> screen_direction( const player_row &row, float heading );
void assign_colors( std::vector<player_row> &rows );
const std::vector<player_row> &players();
void publish_players( std::vector<player_row> rows );
std::string encode_players( const std::vector<player_row> &rows );
bool receive_players( const std::string &payload );

struct line {
    std::string text;
};

// Resolved at submission against the host's own lobby. A later occupant of
// the same nickname must never inherit an outstanding command.
struct host_command {
    enum class action { teleport, kick, kill, set_spawn };
    action kind = action::teleport;
    std::string source;
    std::string destination;
    std::string error;
};
std::optional<host_command> parse_command( const std::string &text, const fp3d_eos::lobby_view &room );
std::optional<host_command> take_command();
void notice( const std::string &text );
bool valid_text( const std::string &text );
bool active();
std::string bubble( std::uint64_t entity );
bool typing();
bool reading_history();
void latest();
void scroll_history( int rows );
bool empty_draft();
void block_input_while_open( const std::shared_ptr<void> &panel );
std::deque<std::string> take_history();
void begin( const std::string &host_connection, std::deque<std::string> history = {} );
void clear();
enum class pointer_target { outside, history, latest };
bool input( const SDL_Event &event, pointer_target hit = pointer_target::outside );
void accept( const std::string &connection, const std::string &payload );
bool returning( const std::string &owner );
void joined( const std::string &owner, const std::string &character, const std::string &nickname );
void departed( const std::string &owner, const std::string &character, const std::string &nickname );
void observe_life( const std::string &owner, const std::string &nickname, bool dead );
void remove( const std::string &key );
void add( const std::string &key, std::uint64_t entity );
std::vector<line> lines( int columns, int history_rows = 5 );
}
