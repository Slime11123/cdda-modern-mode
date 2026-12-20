#pragma once
#ifndef CATA_SRC_MONSTER_ATTITUDE_UI_H
#define CATA_SRC_MONSTER_ATTITUDE_UI_H

#include <string>
#include <utility>
#include "color.h"
#include "monster.h"

// The simulation selects an attitude for the observer. Rendering localizes it.
std::pair<std::string, nc_color> monster_attitude_display( monster_attitude behavior );

#endif // CATA_SRC_MONSTER_ATTITUDE_UI_H
