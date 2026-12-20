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
int extractable_water( const item &corpse );
int water_capacity( const avatar &who, const item_location &loc, const item &corpse );
bool activate_water_extractor( avatar &who, map &here, bionic &bio, item_location corpse,
                               std::vector<item_location> &containers );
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
