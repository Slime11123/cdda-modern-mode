#pragma once
#ifndef CATA_SRC_REALTIME_GROOMING_H
#define CATA_SRC_REALTIME_GROOMING_H

#include <string>
#include <vector>

class avatar;
class Character;
class item_location;
class player_activity;

namespace realtime
{
struct grooming_option {
    std::string label;
    std::string key;
};
std::vector<grooming_option> grooming_options( avatar &who, const item_location &kit, bool beard );
std::vector<grooming_option> barber_options( avatar &who, bool beard, bool ranch );
bool apply_barber_style( avatar &who, bool beard, bool ranch, const std::string &key );
bool start_grooming( avatar &who, const item_location &kit, bool beard,
                     const std::string &choice );
bool valid_grooming( const Character &who, const player_activity &job );
void finish_grooming( Character &who, player_activity &job );
} // namespace realtime

#endif // CATA_SRC_REALTIME_GROOMING_H
