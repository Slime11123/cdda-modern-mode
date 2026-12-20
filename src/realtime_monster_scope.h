#pragma once
#ifndef CATA_SRC_REALTIME_MONSTER_SCOPE_H
#define CATA_SRC_REALTIME_MONSTER_SCOPE_H

#include <cstdint>
#include <string_view>

class Creature;
class mattack_actor;
class spell_type;
class monster;
struct mtype;

namespace realtime
{
enum class audited_monster_effect : std::uint32_t {
    pull = 1 << 0, drag = 1 << 1, leap = 1 << 2, lunge = 1 << 3,
    push_vehicle = 1 << 4, heavy_bash = 1 << 5, crowd_push = 1 << 6,
    death_blast = 1 << 7, splash = 1 << 8, group_bash = 1 << 9, lash = 1 << 10,
    impale = 1 << 11, sap = 1 << 12, shock = 1 << 13, thrown = 1 << 14, slam = 1 << 15,
    fling = 1 << 16
};

bool original_monster_effect( const mtype &type, audited_monster_effect effect );
bool original_monster_attack( const monster &source, const mattack_actor &attack,
                              audited_monster_effect effect );
bool original_attack_template( std::string_view id );
void note_attack_template_source( std::string_view id, std::string_view source );
void reset_attack_template_sources();

// Used only around monster::die's native death spell cast, not scripts that
// happen to pass a dead creature to a general-purpose explosion.
class scoped_native_monster_death
{
    public:
        explicit scoped_native_monster_death( const monster &source );
        ~scoped_native_monster_death();
        scoped_native_monster_death( const scoped_native_monster_death & ) = delete;
    private:
        const monster *previous;
};
bool original_monster_death_spell( const Creature &caster, const spell_type &cast,
                                   audited_monster_effect effect );
} // namespace realtime

#endif // CATA_SRC_REALTIME_MONSTER_SCOPE_H
