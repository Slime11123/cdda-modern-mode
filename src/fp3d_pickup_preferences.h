#pragma once
#ifndef CATA_SRC_FP3D_PICKUP_PREFERENCES_H
#define CATA_SRC_FP3D_PICKUP_PREFERENCES_H

#include <cstdint>

class item;
namespace fp3d_multiplayer
{
struct inventory_snapshot;
}

namespace fp3d_pickup_preferences
{
inline constexpr char option[] = "FP3D_PICKUP_EXPAND_CONTAINERS";
inline constexpr char tree_key[] = "fp3d_inventory_tree_open";

bool expanded( bool nearby, const item &container );
bool expanded( bool nearby, const fp3d_multiplayer::inventory_snapshot &peer, std::uint64_t id );
}

#endif // CATA_SRC_FP3D_PICKUP_PREFERENCES_H
