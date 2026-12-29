#pragma once

#include <initializer_list>
#include <string_view>
#include "realtime_monster_attack.h"
#include "realtime_special_moves.h"

namespace realtime::monster_attack
{
inline int classify( std::string_view id, std::string_view body, std::string_view special )
{
    const auto has = []( std::string_view name, std::initializer_list<std::string_view> terms ) {
        return std::any_of( terms.begin(), terms.end(), [&]( std::string_view part ) {
            return name.find( part ) != std::string_view::npos;
        } );
    };
    if( !special.empty() ) {
        if( special == "SUICIDE" && id == "mon_spider_cellar_leg" ) {
            return disappear;
        }
        if( const int named = named_special( special ); named >= 0 ) {
            return named;
        }
        if( has( special, { "ACID", "acid_spit", "acid_sniper", "acid_spray", "BOOMER", "SPIT_SAP" } ) ) {
            return acid_spray;
        }
        if( has( special, { "SHRIEK", "SCREAM", "spur_shrill" } ) ) {
            return scream;
        }
        if( has( special, { "SHOCKSTORM", "SHOCKING_REVEAL", "TAZER", "shock_blast", "shock_cone" } ) ) {
            return discharge;
        }
        if( has( special, { "SUICIDE", "KAMIKAZE", "boomer_claymore_initial" } ) ) {
            return detonate;
        }
        if( has( special, { "bite", "BITE", "blood_drinking" } ) ) {
            return bite;
        }
        if( has( special, { "claw", "scratch", "swipe", "slash", "cut_throat" } ) ) {
            return rake;
        }
        if( has( special, { "tentacle", "lash", "tail_", "TENDRIL", "VINE", "stretch_attack" } ) ) {
            return lash;
        }
        if( has( special, { "grab", "pull", "drag", "TAKEDOWN", "takedown" } ) ) {
            return grab;
        }
        if( has( special, { "sting", "STING", "INJECT", "BRISTLE" } ) ) {
            return sting;
        }
        if( has( special, { "impale", "IMPALE", "knife", "spear", "rapier", "bayonet", "shiv", "scalpel" } ) ) {
            return thrust;
        }
        if( has( special, { "hoof", "kick", "leg_sweep" } ) ) {
            return kick;
        }
        if( has( special, { "peck", "beak" } ) ) {
            return peck;
        }
        if( has( special, { "antler", "stag_smash", "headbutt", "charge", "gore", "push_away" } ) ) {
            return ram;
        }
        if( has( special, { "LUNGE", "leap", "pounce" } ) ) {
            return pounce;
        }
        if( has( special, { "smash", "SMASH", "slam", "feral_weapon", "FLESH_GOLEM" } ) ) {
            return smash;
        }
        if( has( special, { "SPIT", "gun", "spell", "GRENADIER", "ranged", "shoot" } ) ) {
            return -1;
        }
    }
    if( body == "human" && !has( id, { "mon_zombie_dog", "mon_zombie_horse" } ) ) {
        return smash;
    }
    if( body == "migo" || has( id, { "twisting_blade", "jabberwock", "sloth" } ) ) {
        return rake;
    }
    if( has( id, { "turret", "robot", "bot_", "_bot", "drone", "hack", "mech_", "robofac", "mon_dispatch", "crows_m", "talon_m" } ) ||
        ( id.size() >= 3 && id.substr( id.size() - 3 ) == "bot" ) ) {
        return mechanical;
    }
    if( has( id, { "tentacle", "tendril", "vine", "triffid", "kraken", "octopus", "appendage", "roper", "biollante", "leech_" } ) ) {
        return lash;
    }
    if( body == "blob" || has( id, { "blob", "slime", "ooze", "shoggoth", "archunk", "shifting_mass", "slug", "fungal", "spore", "vortex" } ) ) {
        return surge;
    }
    if( id == "mon_bat" || has( id, { "mon_bat_", "flying_polyp" } ) ) {
        return dive;
    }
    if( body == "fish" || has( id, { "tadpole", "muskrat", "otter", "skunk", "raccoon", "weasel",
                                     "mon_dog_", "centipede", "nether_eater", "snail" } ) ) {
        return bite;
    }
    if( has( id, { "_rat", "molerat", "mouse", "shrew", "lemming", "chipmunk", "opossum", "squirrel",
                   "groundhog", "fish_", "gator", "beaver", "larva", "coyote" } ) &&
        body != "crab" && body != "human" && body != "insect" ) {
        return bite;
    }
    if( body == "frog" || has( id, { "rabbit", "mon_hare", "mon_frog", "raptor", "bobcat", "spider", "zpider" } ) ) {
        return pounce;
    }
    if( id == "mon_bee" || has( id, { "wasp", "mon_bee_", "scorpion", "mosquito", "hornet",
                                      "mon_dermatik" } ) ) {
        return sting;
    }
    if( body == "bird" || has( id, { "chicken", "raven", "penguin", "turkey", "goose", "pidgeon", "cockatrice" } ) ) {
        return peck;
    }
    if( body == "flying insect" || has( id, { "dragonfly", "butterfly" } ) ) {
        return dive;
    }
    if( body == "crab" || body == "insect" || has( id, { "mon_ant_", "lobster", "crab" } ) ) {
        return clamp;
    }
    if( body == "horse" || body == "cow" || body == "pig" ||
        has( id, { "deer", "moose", "bison", "boar", "zombull", "rhino", "goat", "sheep" } ) ) {
        return ram;
    }
    if( body == "kangaroo" ) {
        return kick;
    }
    if( body == "bear" || has( id, { "bear", "razorclaw", "wolverine" } ) ) {
        return rake;
    }
    if( body == "spider" || has( id, { "mon_cat", "cougar", "lynx", "tiger", "panther" } ) ) {
        return pounce;
    }
    if( body == "dog" || body == "fish" || body == "snake" || body == "lizard" ||
        body == "turtle" || has( id, { "dog", "wolf", "hound", "rat_", "shark", "snake", "worm" } ) ) {
        return bite;
    }
    if( has( id, { "zombie", "mon_feral", "mon_skeleton", "flesh_golem", "shambler", "irradiated_wanderer" } ) ) {
        return smash;
    }
    return lunge;
}

} // namespace realtime::monster_attack
