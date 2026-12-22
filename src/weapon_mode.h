#pragma once
#ifndef CATA_SRC_WEAPON_MODE_H
#define CATA_SRC_WEAPON_MODE_H

#include <chrono>
#include <string>
#include <vector>

class Character;
class Creature;
class item;

namespace weapon_mode
{
struct option {
    std::string id;
    std::string label;
    std::string detail;
    bool passive;
    bool locked = false; // Temporary style condition, visible but not selectable.
};
std::vector<option> options( const std::string &weapon, bool realtime );
std::vector<option> options( const Character &who, bool realtime );
std::string selected( const Character &who );
std::string selected( const Character &who, const item &weapon );
bool select( Character &who, const std::string &weapon, const std::string &id );

// The authority advances only control effects created by weapon and style techniques.
void advance( Creature &target, std::chrono::milliseconds elapsed );
bool timed( const Creature &target, const std::string &effect );
void forget( Creature &target, const std::string &effect );

#if defined(TILES) && defined(ENABLE_FP3D)
inline std::string peer_request;
inline bool wheel_open = false;
bool input_allowed();
void show( bool open );
#endif
}
#endif
