#pragma once
#ifndef CATA_SRC_FP3D_MENU_DEMO_H
#define CATA_SRC_FP3D_MENU_DEMO_H

#include "safe_reference.h"

class vehicle;

namespace fp3d_menu
{
inline constexpr const char *background_option = "FP3D_DYNAMIC_MENU_BACKGROUND";
// Bound only for the duration of the isolated worker's driving shot.
inline safe_reference<vehicle> cruise_vehicle;
} // namespace fp3d_menu

#endif // CATA_SRC_FP3D_MENU_DEMO_H
