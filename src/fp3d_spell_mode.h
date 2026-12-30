#pragma once
#ifndef CATA_SRC_FP3D_SPELL_MODE_H
#define CATA_SRC_FP3D_SPELL_MODE_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class avatar;

namespace fp3d_spell_mode
{
struct entry {
    std::string id;
    int level = 0;
    int cost = 0;
    int moves = 0;
    int range = 0;
    int failure = 0;
    bool favorite = false;
    bool automatic = false;
    bool available = true;
    // Empty for learned spells. The item type distinguishes granted spells from learned copies.
    std::string wand = {};
};
struct book {
    int mana = 0;
    int maximum = 0;
    std::vector<entry> spells;
};
book capture( avatar &who );

// Presentation belongs to this screen only. Never consult this when simulating another player.
struct selection : entry {
    std::string name;
    std::string price;
    std::uint64_t locked_monster = 0;

    int layer = 0;
    bool layer_aim = false;

    bool instant() const {
        return moves <= 0;
    }

    bool lock_on_press( std::uint64_t entity ) {
        if( instant() || automatic || locked_monster || !entity ) {
            return false;
        }
        locked_monster = entity;
        return true;
    }
};
inline std::optional<selection> selected;
void sample_layer( bool aiming, int z );

// Local bindings never retain a monster from an earlier cast. Authority still
// checks the caster, source, target and payment on every click.
inline std::array<std::optional<selection>, 8> shortcuts;
void load_shortcuts( const std::string &owner );
bool save_shortcuts();
inline bool select_shortcut( int index ) {
    if( index < 0 || index >= static_cast<int>( shortcuts.size() ) || !shortcuts[index] ) {
        return false;
    }
    selected = shortcuts[index];
    selected->locked_monster = 0;
    return true;
}

// The first button owns the gesture until LMB is released. Crossing from
// casting to a weapon mid-press would otherwise fire or raise a guard.
struct gesture {
    bool casting = false;
    bool weapon = false;

    bool aiming( bool right, bool left, bool started ) const {
        return !weapon && ( right || ( started && casting && left ) );
    }

    void sample( bool pressed, bool down, bool with_aim ) {
        if( pressed ) {
            casting = with_aim;
            weapon = !with_aim;
        } else if( !down ) {
            casting = weapon = false;
        }
    }
};
inline gesture buttons;
} // namespace fp3d_spell_mode
#endif
