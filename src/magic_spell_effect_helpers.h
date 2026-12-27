#pragma once
#ifndef CATA_SRC_MAGIC_SPELL_EFFECT_HELPERS_H
#define CATA_SRC_MAGIC_SPELL_EFFECT_HELPERS_H

#include <functional>
#include <set>

#include "coords_fwd.h"

class Creature;
class spell;

// Native candidates before the final random draw. Multiplayer additionally
// checks visibility and party safety before committing to a target.
std::set<tripoint_bub_ms> random_spell_targets( const spell &sp, const Creature &caster,
        const tripoint_bub_ms &caster_pos );

// spells do not reduce in damage the further away from the epicenter the targets are
// rather they do their full damage in the entire area of effect
std::set<tripoint_bub_ms> calculate_spell_effect_area( const spell &sp,
        const tripoint_bub_ms &target, const Creature &caster );

// Add deterministic follow-up attacks at the original target for display and
// party safety. This does not execute an effect or choose a random target.
void include_spell_impacts( const spell &sp, const tripoint_bub_ms &target, const Creature &caster,
                            std::set<tripoint_bub_ms> &area, bool visible_only = false );

// Group previews check occupancy only. The resolving cast also checks the rolled type.
void filter_peer_summon_sites( const spell &sp, const tripoint_bub_ms &target,
                               std::set<tripoint_bub_ms> &area );

#endif // CATA_SRC_MAGIC_SPELL_EFFECT_HELPERS_H
