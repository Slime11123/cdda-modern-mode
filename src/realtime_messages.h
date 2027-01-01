#pragma once

#include <string>

#include "enums.h"

class avatar;
class Character;
class Creature;

namespace realtime
{
// Coalesce pellets and simultaneous contacts into one flash for the attacker.
void record_attack_contact( const Creature *source, const Creature &target );
bool guest_hit_pending( const avatar &recipient );
void consume_guest_hit( const avatar &recipient );

// Only an attached guest has a channel. Notices are discarded when that body leaves.
void queue_guest_notice( const avatar &recipient, const std::string &text,
                         game_message_type type = m_neutral );
const std::string *guest_notice( const avatar &recipient );
game_message_type guest_notice_type( const avatar &recipient );
void consume_guest_notice( const avatar &recipient );

// Native actions can call add_msg() deep inside callbacks. Bind those calls
// to the acting player without changing the local avatar or the game map.
class scoped_player_messages
{
    public:
        // A null recipient discards messages during remote character loading.
        explicit scoped_player_messages( const Character *recipient );
        ~scoped_player_messages();
        scoped_player_messages( const scoped_player_messages & ) = delete;
        scoped_player_messages &operator=( const scoped_player_messages & ) = delete;

        // True means the text must not enter the local player's log.
        static bool redirect( const std::string &text, game_message_type type );

    private:
        const Character *recipient;
        const scoped_player_messages *previous;
        static thread_local const scoped_player_messages *current;
};
}
