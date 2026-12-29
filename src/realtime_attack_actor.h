#pragma once
#ifndef CATA_SRC_REALTIME_ATTACK_ACTOR_H
#define CATA_SRC_REALTIME_ATTACK_ACTOR_H

#include "mattack_actors.h"
#include "realtime_attack_style.h"

namespace realtime
{
inline int attack_animation( const mtype &type, const std::string &key )
{
    const auto it = type.special_attacks.find( key );
    if( it != type.special_attacks.end() ) {
        const auto *actor = it->second.get();
        if( const auto *gun = dynamic_cast<const gun_actor *>( actor ) ) {
            return monster_attack::gun_animation( gun->gun_type.str(),
                    gun->fake_skills.count( skill_id( "throw" ) ) != 0 );
        }
        if( const auto *caster = dynamic_cast<const mon_spellcasting_actor *>( actor ) ) {
            return monster_attack::spell_animation( caster->spell_data.id.str() );
        }
        if( dynamic_cast<const bite_actor *>( actor ) ) {
            return monster_attack::bite;
        }
        if( dynamic_cast<const leap_actor *>( actor ) ) {
            return monster_attack::pounce;
        }
        if( const auto *melee = dynamic_cast<const melee_actor *>( actor ) ) {
            if( melee->is_grab && key.find( "bite" ) == std::string::npos &&
                key.find( "scratch" ) == std::string::npos && key.find( "tentacle" ) == std::string::npos ) {
                return monster_attack::grab;
            }
        }
    }
    const int action = monster_attack::classify( type.id.str(), type.bodytype, key );
    // Resolve on the authority. A client may only have a fallback skin or
    // a glyph, and cannot tell a zombie from another caller by its artwork.
    // Only ambient calls lose the cue. Combat shrieks keep their warning waves.
    if( key == "PARROT" || key == "PARROT_AT_DANGER" ) {
        static const species_id zombie( "ZOMBIE" );
        if( type.in_species( zombie ) || type.id.str().compare( 0, 10, "mon_zombie" ) == 0 ) {
            return monster_attack::zombie_voice;
        }
    }
    return action < 0 && !key.empty() ? monster_attack::cast_spell : action;
}
} // namespace realtime
#endif
