#pragma once
#ifndef CATA_SRC_FP3D_TARGETED_BIONIC_H
#define CATA_SRC_FP3D_TARGETED_BIONIC_H

#include <vector>

#include "coords_fwd.h"

class Character;
class avatar;
class map;
class item;
class item_location;
struct bionic;

namespace realtime
{
// Stock, non-scripted abilities which can take an explicit nearby map target.
bool targeted_implant( const bionic &bio );
bool water_extractor( const bionic &bio );
struct liquid_pour;
int extractable_water( const item &corpse );
// Extracted water has no item_location until poured. Keep the same destination
// checks as pouring from a bottle, without inventing a temporary inventory item.
std::vector<liquid_pour> extraction_sites( const avatar &who, map &here, const item &water );
std::vector<liquid_pour> water_extraction_sites( const avatar &who, map &here, const item &corpse );
int pour_extracted_water( Character &who, map &here, const liquid_pour &plan, item &water );
int water_capacity( const avatar &who, const item_location &loc, const item &corpse );
bool activate_water_extractor( avatar &who, map &here, bionic &bio, item_location corpse,
                               std::vector<liquid_pour> &containers );
// Only valid during native activation. Retain the UID, never the pointer.
const bionic *casting_implant( const Character &who, const tripoint_abs_ms &target );
bool implant_spell_targetable( const avatar &who, map &here, const bionic &bio,
                               const tripoint_abs_ms &target );
bool implant_targetable( const avatar &who, map &here, const bionic &bio,
                         const tripoint_abs_ms &target );
bool activate_targeted_implant( avatar &who, map &here, bionic &bio,
                                const tripoint_abs_ms &target );
}
#endif
