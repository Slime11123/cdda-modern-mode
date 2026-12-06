#pragma once
#ifndef CATA_SRC_FP3D_EQUIPMENT_ACTIVITY_H
#define CATA_SRC_FP3D_EQUIPMENT_ACTIVITY_H

#include <optional>

#include "coordinates.h"
#include "fp3d_player_actions.h"

namespace fp3d_compositor
{
// Same gameplay notification as the compositor API; equipment simulation does
// not need the full 3D renderer declarations.
void player_activity_started( fp3d_player_model::activity_action action,
                              std::optional<tripoint_abs_ms> target );
} // namespace fp3d_compositor

#endif // CATA_SRC_FP3D_EQUIPMENT_ACTIVITY_H
