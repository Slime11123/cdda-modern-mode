#pragma once
#ifndef CATA_SRC_FP3D_NPC_DIALOGUE_H
#define CATA_SRC_FP3D_NPC_DIALOGUE_H

#if defined(_WIN32) && defined(TILES) && defined(ENABLE_FP3D)
#include <cstdint>
#include <future>
#include <optional>
#include <string>
#include <vector>

#include "character_id.h"
#include "fp3d_ai_api.h"
#include "item_location.h"

class avatar;
class map;
class npc;
struct dialogue;

namespace fp3d_npc_dialogue
{
inline constexpr int max_input_bytes = 1200;
inline constexpr int max_prompt_bytes = 12000;

struct exchange {
    character_id speaker;
    character_id player;
    std::uint64_t world = 0;
    std::string input;
    std::vector<item_location> gifts;
    bool allow_effects = false;
    bool shares_inventory = false;
    bool shared_player_equipment = false;
    bool memory_enabled_at_request = false;
    std::shared_future<fp3d_ai_api::test_result> response;
};

struct reply {
    std::string text;
    bool hostile = false;
};

struct player_equipment_observation {
    std::string wielded;
    std::vector<std::string> worn;
};

std::optional<player_equipment_observation> observe_player_equipment( const npc &observer,
        const avatar &player, const map &here );
struct nearby_creature_observation {
    std::string name;
    std::string attitude;
    std::string condition;
    int distance;
};

std::vector<nearby_creature_observation> observe_nearby_creatures( const npc &observer,
        const map &here, int radius );
std::vector<std::string> player_memories( const npc &speaker, character_id player,
        const fp3d_ai_api::settings &config );
void remember_player_event( npc &speaker, character_id player, const std::string &event,
                            const fp3d_ai_api::settings &config );
const char *default_prompt();
bool player_enabled();
bool guest_enabled();
bool on_realtime();
bool keep_vanilla_chatter();
std::optional<exchange> ask( npc &speaker, const std::string &input );
std::optional<exchange> ask( npc &speaker, const std::string &input, avatar &player );
// An empty reply body signifies a failed or invalidated request.
std::optional<reply> poll( exchange &pending, dialogue &conversation, npc &speaker );
void on_turn();
// Advances ambient speech while waiting for player input. Returns true when a line was displayed.
bool on_idle();
void reset();
} // namespace fp3d_npc_dialogue
#endif
#endif // CATA_SRC_FP3D_NPC_DIALOGUE_H
