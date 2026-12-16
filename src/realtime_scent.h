#pragma once
#ifndef CATA_SRC_REALTIME_SCENT_H
#define CATA_SRC_REALTIME_SCENT_H

#include "coordinates.h"

class avatar;
class Character;
class map;
class monster;
class scent_map;

namespace realtime
{
// A short-lived view in the querying monster's coordinates. The field itself
// is anchored to the map origin where the player last left a trail.
struct scent_trace {
    const scent_map *field = nullptr;
    avatar *source = nullptr;
    point_rel_ms offset{};
    int strength = 0;
    int get( const tripoint_bub_ms &p ) const;
};

void mark_guest_scent( avatar &guest, map &area, bool diffuse );
void forget_guest_scent( const Character &guest );
scent_trace strongest_scent( const monster &who, const map &area );
void apply_scent_field( scent_map &local, const tripoint_bub_ms &p, int value, bool maximum );
}
#endif
