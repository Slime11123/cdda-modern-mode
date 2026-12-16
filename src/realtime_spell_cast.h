#pragma once
#ifndef CATA_SRC_REALTIME_SPELL_CAST_H
#define CATA_SRC_REALTIME_SPELL_CAST_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "item_location.h"

#include "type_id.h"

class Character;
class player_activity;
class spell;

namespace realtime
{
// Mark an ordinary spell activity with the caster position and source type.
// The scheduler spends action time only. A ready cast can wait without a UI.
bool start_spell_cast( Character &who, player_activity job );
bool valid_spell_cast( Character &who, const player_activity &job );
bool spell_cast_ready( const player_activity &job );
// A guest may select payment after the timer expires, without opening any
// host UI. Only display fields leave the server. Replies are row indices.
struct spell_option {
    std::string id;
    int count = 0;
    int detail = 0;
    int hp = 0;
    size_t alternative = 0;
    std::vector<item_location> sources;
};
struct spell_group {
    std::string kind;
    std::vector<spell_option> options;
};
struct spell_offer {
    std::uint64_t assignment = 0;
    std::uint64_t owner = 0;
    std::string name;
    std::vector<spell_group> groups;
};
std::shared_ptr<const spell_offer> offer_spell_payment( Character &who );
bool answer_spell_payment( Character &who, const spell_offer &offer,
                           const std::vector<int> &answers );
bool peer_self_spell( const spell &sp );
bool peer_aimed_spell( const spell &sp );
bool peer_ground_spell( const spell &sp );
bool peer_support_spell( const spell &sp );
bool valid_peer_cast( Character &who, const player_activity &job );
void finish_spell_cast( Character &who );
std::optional<bodypart_id> choose_blood_source( Character &who, int cost );
} // namespace realtime

#endif // CATA_SRC_REALTIME_SPELL_CAST_H
