#pragma once

#include <chrono>
#include <deque>
#include <string>
#include <vector>
#include "coordinates.h"

class Creature;
class map;
enum game_message_type : int;
namespace fp3d_projectile_fx
{
enum class kind : unsigned;
}
namespace fp3d_multiplayer
{
// The simulation supplies the traversed tiles, including misses, before local rendering.
void record_projectile( const std::vector<tripoint_abs_ms> &path, fp3d_projectile_fx::kind type );
void render_native_strike( const map &area, const tripoint_bub_ms &origin,
                           const tripoint_bub_ms &target, fp3d_projectile_fx::kind type,
                           const std::vector<tripoint_bub_ms> *route = nullptr );
void render_native_monster_burst( const map &area, const tripoint_bub_ms &origin,
                                  const std::vector<tripoint_bub_ms> &actual_tiles,
                                  fp3d_projectile_fx::kind type,
                                  const std::vector<tripoint_bub_ms> *endpoints = nullptr );

// Capture one resolved hit independently of the host's local message and animation settings.
void share_combat_text( const Creature &source, const Creature &target, int damage,
                        game_message_type quality, const std::string &part, bool host_native );

struct host_impact {
    tripoint_abs_ms position;
    int damage;
    int hp;
    int maximum;
    std::chrono::steady_clock::time_point time;
};
const std::deque<host_impact> &host_impacts( std::chrono::steady_clock::time_point now );
void record_creature_impact( const Creature &target, int damage, bool died = false,
                             const Creature *source = nullptr );
}
