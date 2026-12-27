#pragma once
#ifndef CATA_SRC_REALTIME_SPELL_CHOICE_H
#define CATA_SRC_REALTIME_SPELL_CHOICE_H
#include <optional>
#include <string>
#include <vector>
#include "coordinates.h"
#include "item_location.h"

class Character;
class item;
class teleporter_list;
class spell;

namespace realtime
{
// One long picker at the end of the material / tool steps. A selection
// fits in a 512-byte interaction request even when every row is selected.
inline constexpr size_t spell_picker_limit = 256;
inline constexpr size_t spell_option_budget = spell_picker_limit + 96;
inline bool long_spell_picker( const std::string &kind )
{
    return kind == "subject" || kind == "food" || kind == "gate";
}
inline bool adjacent_script_aim( const std::string &id )
{
    return id == "druid_create_temporary_spring" || id == "druid_wood_living_tree_spell" ||
           id == "goblin_tame_warg_spell";
}
inline bool script_aim( const std::string &id )
{
    return adjacent_script_aim( id ) || id == "earthshaper_diggable_teleport" ||
           id == "druid_summon_brambles";
}

// Supplemental native choices for a single detached cast. Never persist a
// pointer to the character or an inventory handle in a network message.
struct spell_choice {
    Character *owner = nullptr;
    std::string spell_name;
    std::optional<tripoint_abs_ms> tile;
    std::vector<item_location> items;
    std::string part;
    int branch = -1;
    bool remote = false;
};
inline thread_local const spell_choice *current_spell_choice = nullptr;
inline const spell_choice *choice_for( const Character *actor )
{
    return actor && current_spell_choice && current_spell_choice->owner == actor ?
           current_spell_choice : nullptr;
}
struct known_gate {
    std::string name;
    tripoint_abs_omt position;
};
std::vector<known_gate> known_spell_gates( const teleporter_list &gates );
std::optional<tripoint_abs_ms> spell_gate_tile( const tripoint_abs_omt &where );
// The existing wand wire field carries the granting item type, never a
// client-provided inventory index. Resolve the actual held dose every time.
bool aimed_consumable( const std::string &type );
bool aimed_weapon( const std::string &type );
bool aimed_wearable( const std::string &type );
std::vector<std::string> equipped_spell_sources( Character &who );
item_location equipped_cast_source( Character &who, const std::string &type );
item_location held_cast_source( Character &who );
bool equipped_spell_target( Character &who, const spell &sp, const tripoint_bub_ms &tile,
                              const std::string *binding = nullptr, bool check_area = true );
std::optional<spell> wand_spell( Character &who, const std::string &type );
bool start_wand_cast( Character &who, const std::string &type, const std::string &id,
                      const tripoint_bub_ms &tile );
int ui_spell_range( Character &who, const spell &sp );
bool peer_magic_item( const Character &who, const item_location &source );
int earth_gate_distance( Character &who );
bool personal_magic_food( const item &food );
bool magic_injection( const item &dose );
bool in_earth_gate_range( Character &who, const tripoint_abs_ms &tile );
bool valid_script_tile( Character &who, const spell &sp, const tripoint_abs_ms &tile );
std::vector<item_location> spell_item_options( Character &who, const std::string &id );
} // namespace realtime
#endif
