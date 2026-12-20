#pragma once
#ifndef CATA_SRC_FACTION_REPORTS_H
#define CATA_SRC_FACTION_REPORTS_H

#include <string>
#include <utility>
#include <vector>

#include "color.h"

class basecamp;
class Character;
struct mtype;
class npc;

namespace faction_reports
{
bool valid_camp_name( const std::string &name );
int contact( const npc &person, const Character &viewer, bool nearby,
             std::string &label, nc_color &color );
// Return the native contact mode (0 unavailable, 1 nearby, 2 radio).
int follower( const npc &person, const Character &viewer, bool nearby,
              std::vector<std::pair<nc_color, std::string>> &lines );
std::vector<std::pair<nc_color, std::string>> camp( const basecamp &site, Character &viewer );
std::vector<std::string> creature( const mtype &mon );
}

#endif // CATA_SRC_FACTION_REPORTS_H
