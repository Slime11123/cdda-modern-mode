#pragma once
#ifndef CATA_SRC_ITEM_SPAWN_RATE_H
#define CATA_SRC_ITEM_SPAWN_RATE_H

namespace item_group
{
// Resolve against the current world each time. A missing or invalid setting
// must not turn the neutral multiplier into a zero chance of spawning loot.
float spawn_rate();
} // namespace item_group

#endif // CATA_SRC_ITEM_SPAWN_RATE_H
