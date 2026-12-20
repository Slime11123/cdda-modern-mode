#pragma once
#include <string>

class Character;
class item;

struct fp3d_gun_stats {
    bool valid = false;
    int condition = 0;
    int damage = 0;
    int range = 0;
    int dispersion = 0;
    int sights = 0;
    int recoil = 0;
    int noise = 0;
    int grams = 0;
    int rounds = 0;
    int capacity = 0;
    std::string ammo;

    static fp3d_gun_stats capture( const item &gun, const Character &actor );
};
