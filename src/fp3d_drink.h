#pragma once
#ifndef CATA_SRC_FP3D_DRINK_H
#define CATA_SRC_FP3D_DRINK_H

class item_location;
class avatar;

namespace fp3d_inventory
{
inline constexpr char drink_contents[] = "fp3d_drink_contents";
// Resolve a single serving directly inside food packaging, never search a bag.
item_location contained_serving( item_location vessel, const avatar &who );
// Drinks only, for callers that specifically need a liquid.
item_location contained_drink( item_location vessel, const avatar &who );
}

#endif
