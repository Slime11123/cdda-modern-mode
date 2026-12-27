#pragma once
#include <functional>
#include <optional>
#include <vector>

#include "coordinates.h"

class avatar;
class cata_path;
class map;

namespace fp3d_multiplayer
{
// A character's first tile belongs to the save, not its display name or room.
void record_birth( avatar &who );
std::optional<tripoint_abs_ms> character_origin( const avatar &who );
std::optional<tripoint_abs_ms> restore_origin( avatar &who, const cata_path &dir );
bool remember_origin( const cata_path &dir, const tripoint_abs_ms &pos );
bool set_world_spawn( const cata_path &dir, const tripoint_abs_ms &pos );
std::optional<tripoint_abs_ms> world_origin( const cata_path &dir, bool explicit_only = false );
std::optional<tripoint_abs_ms> nearest_spawn( const tripoint_abs_ms &center,
        const std::function<bool( const tripoint_abs_ms & )> &allowed );
bool safe_spawn( const tripoint_abs_ms &pos, const std::vector<tripoint_abs_ms> &reserved );
std::optional<tripoint_abs_ms> find_respawn( map &primary, const tripoint_abs_ms &center,
        const std::vector<tripoint_abs_ms> &occupied );
}
