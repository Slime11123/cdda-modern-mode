#pragma once
#ifndef CATA_SRC_REALTIME_SPELL_CAST_H
#define CATA_SRC_REALTIME_SPELL_CAST_H

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "coords_fwd.h"
#include "item_location.h"

#include "type_id.h"

class Character;
class Creature;
class monster;
class player_activity;
class spell;

namespace realtime
{
// Mark an ordinary spell activity with the caster position and source type.
// The scheduler spends action time only. A ready cast can wait without a UI.
bool start_spell_cast( Character &who, player_activity job );
// A dash follows a walkable path, stopping before its intended victim.
std::vector<tripoint_bub_ms> spell_dash_path( const Character &who, const tripoint_bub_ms &tile );
bool step_guest_dash( Character &who, const tripoint_bub_ms &tile );
std::optional<tripoint_bub_ms> spell_followup_target( const spell &parent, const spell &child,
        Creature &source, const tripoint_bub_ms &origin );
bool free_ground_target( const spell &sp );
bool pointer_spell_target( Character &who, const spell &sp, const tripoint_bub_ms &tile );
monster *visible_spell_monster( Character &who, std::uint64_t id );
bool bind_spell_monster( Character &who, std::uint64_t id );
bool follow_spell_monster( Character &who );
bool valid_spell_cast( Character &who, const player_activity &job );
bool spell_cast_ready( const player_activity &job );
// A guest may select payment after the timer expires, without opening any
// host UI. Only display fields leave the server. Replies are row indices.
struct spell_circuit {
    using part = std::pair<std::uint64_t, std::uint64_t>;
    part socket;
    std::map<part, float> batteries;
    std::map<part, part> cables;
    std::int64_t charge = 0;
    double loss = 0;

    bool operator==( const spell_circuit &other ) const {
        // An unchanged network can gain or lose charge during the picker.
        return socket == other.socket && batteries == other.batteries && cables == other.cables;
    }
};

struct spell_option {
    std::string id;
    int count = 0;
    int detail = 0;
    int hp = 0;
    size_t alternative = 0;
    std::vector<item_location> sources;
    // Server only. Pin the supply mode as well as the original devices.
    bool ups = false;
    bool bionic = false;
    bool ups_from_bionics = false;
    std::map<size_t, spell_circuit> circuits = {};

    bool powered() const {
        return ups || bionic || !circuits.empty();
    }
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
enum class spell_refusal { none, changed, tools, bionic };
bool answer_spell_payment( Character &who, const spell_offer &offer,
                           const std::vector<int> &answers, spell_refusal *reason = nullptr );
bool peer_failure_scripts( const std::vector<effect_on_condition_id> &effects );
bool peer_proficiency_effect( const effect_on_condition_id &id );
bool peer_spell_script( const spell &sp );
bool peer_recall_available( const Character &who, const spell &sp );
void prepare_peer_spellbook( Character &who );
bool peer_self_spell( const spell &sp );
// Learned personal spells only. Artifact activation has a narrower contract.
bool peer_personal_spell( const spell &sp );
// The caster can be the origin of an area without being an affected target.
bool peer_centered_spell( const Character &who, const spell &sp );
bool peer_monster_spell( const spell &sp );
bool peer_random_spell( const spell &sp );
bool peer_aimed_spell( const spell &sp );
bool peer_ground_spell( const spell &sp );
bool peer_support_spell( const spell &sp );
bool valid_peer_cast( Character &who, const player_activity &job );
void finish_spell_cast( Character &who );
std::optional<bodypart_id> choose_blood_source( Character &who, int cost );
} // namespace realtime

#endif // CATA_SRC_REALTIME_SPELL_CAST_H
