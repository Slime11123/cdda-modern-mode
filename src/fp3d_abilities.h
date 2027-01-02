#pragma once
#ifndef CATA_SRC_FP3D_ABILITIES_H
#define CATA_SRC_FP3D_ABILITIES_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "type_id.h"
#include "coordinates.h"

class avatar;
class map;

namespace fp3d_abilities
{
// Local UI state only. The simulation validates the actor and derives the weapon anew.
struct mutation_aim {
    trait_id id;
    std::string name;
    int range;
};
inline std::optional<mutation_aim> aimed_mutation;
bool targeted_mutation( const trait_id &id );
bool select_targeted_mutation( const trait_id &id, const std::string &name );
std::string targeting_hint();
bool fire_targeted_mutation( avatar &who, map &area, const trait_id &id, const tripoint_abs_ms &target );

enum class bionic_control { power, weapon, fuel };
inline constexpr std::array<int, 7> fuel_limits = { 100, 90, 70, 50, 30, 10, -1 };
struct bionic_request {
    unsigned int uid;
    bionic_control control;
    int fuel_percent = 0; // Zero opens the classic chooser. Negative one disables the limit.
};
using ability_request = std::variant<trait_id, bionic_request, matype_id, bool>;

std::vector<matype_id> available_styles( avatar &you );
bool verified_form( const trait_id &id );
bool direct_mutation( const avatar &viewer, const trait_id &id );
bool mutation_ready( const avatar &you, const trait_id &id );
bool peer_self_scripts( const std::vector<effect_on_condition_id> &effects );
bool execute( avatar &you, const ability_request &request, bool &close );
}
#endif
#endif
