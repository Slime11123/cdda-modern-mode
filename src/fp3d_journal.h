#pragma once
#ifndef CATA_SRC_FP3D_JOURNAL_H
#define CATA_SRC_FP3D_JOURNAL_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <optional>
#include <string>
#include <vector>
#include "coordinates.h"
#include "npc_orders.h"
class avatar;
class map;
class npc;
namespace fp3d_journal
{
struct mission_entry {
    int id = -1;
    int state = 0; // Active, completed, failed.
    bool tracked = false;
    std::string name;
    std::string description;
    std::string destination;
    std::string deadline;
};
struct person_entry {
    tripoint_abs_ms position;
    std::string name;
    std::string attitude;
    int distance = 0;
    bool ally = false;
    bool following = false;
    int id = -1;
    bool can_follow = false;
    bool can_guard = false;
    std::string following_name;
    bool speaking = false;
    std::string work;
    bool at_camp = false;
    bool on_assignment = false;
    bool passenger = false;
    bool driving = false;
    std::optional<npc_opinion> opinion;
    bool can_talk = false;
};
struct model {
    std::vector<mission_entry> missions;
    std::vector<person_entry> people;
};
model capture( const avatar &you, map &here, bool include_people = true );
std::vector<person_entry> capture_people( const avatar &you, const map &here );
bool track( avatar &you, int mission_id );
bool issue_order( avatar &you, const map &here, int npc_id,
                  const tripoint_abs_ms &expected_position, npc_orders::kind order );
int issue_squad_order( avatar &you, const map &here, npc_orders::kind order );
// Revalidate identity, unchanged position and native perception immediately before dialogue.
std::optional<tripoint_bub_ms> dialogue_target( const avatar &you, const map &here, int npc_id,
        const tripoint_abs_ms &expected_position );
npc *realtime_dialogue_target( const avatar &you, const map &here, int npc_id );
}
#endif
#endif
