#pragma once
#ifndef CATA_SRC_OVERMAP_SIGHT_H
#define CATA_SRC_OVERMAP_SIGHT_H

#include <cstdint>
#include "coordinates.h"

// The active world's native overmap is the persistent room survey. The counter
// only invalidates open map windows and is never used as a character identity.
void reveal_overmap_sight( const tripoint_abs_omt &origin, int distance );
std::uint64_t overmap_sight_revision();

#endif
