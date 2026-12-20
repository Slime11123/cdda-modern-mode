#pragma once
#ifndef CATA_SRC_OVERMAP_VERTICAL_NOTES_H
#define CATA_SRC_OVERMAP_VERTICAL_NOTES_H

#include <functional>
#include <string>

#include "coordinates.h"

// The room shares known terrain, but the note store is per player.
void mark_vertical_connections( const tripoint_abs_omt &destination, int z_before,
        const std::function<bool( const tripoint_abs_omt & )> &has_note,
        const std::function<void( const tripoint_abs_omt &, const std::string & )> &add_note );

#endif // CATA_SRC_OVERMAP_VERTICAL_NOTES_H
