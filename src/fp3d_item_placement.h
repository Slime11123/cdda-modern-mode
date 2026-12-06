#pragma once
#ifndef CATA_SRC_FP3D_ITEM_PLACEMENT_H
#define CATA_SRC_FP3D_ITEM_PLACEMENT_H

#include <list>
#include <optional>

#include "coordinates.h"

class Character;
class item;
class map;
enum class item_drop_reason : int;

// nullopt for no confirmed placement, true for cargo, false for the map.
std::optional<bool> put_into_vehicle_or_drop_tracked( Character &you, item_drop_reason reason,
        const std::list<item> &items, map *here, const tripoint_bub_ms &where, bool force_ground );

#endif // CATA_SRC_FP3D_ITEM_PLACEMENT_H
