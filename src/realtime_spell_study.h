#pragma once
#ifndef CATA_SRC_REALTIME_SPELL_STUDY_H
#define CATA_SRC_REALTIME_SPELL_STUDY_H

#include <string>

class Character;
class item_location;
class player_activity;
class spell_type;

namespace realtime
{
// Only the presentation loop may ask for a spell, duration and class consent.
std::string spell_class_prompt( const spell_type &sp, Character &who );
bool choose_spell_study( Character &who, const item_location &source, const item_location &device );
bool spell_source_available( const Character &who, const item_location &source,
                             const item_location &device );
bool start_spell_study( Character &who, player_activity job, const item_location &source,
                        const item_location &device, const std::string &confirmed_class );
bool valid_spell_study( const Character &who, const player_activity &job );
} // namespace realtime

#endif // CATA_SRC_REALTIME_SPELL_STUDY_H
