#pragma once
#ifndef CATA_SRC_FP3D_MENU_DEMO_H
#define CATA_SRC_FP3D_MENU_DEMO_H

#include <cstdint>

#include "safe_reference.h"

class vehicle;

namespace fp3d_menu
{
inline constexpr const char *background_option = "FP3D_DYNAMIC_MENU_BACKGROUND";

// The title's own timed input already wakes for a new frame. Nested dialogs
// can block indefinitely, so repaint their retained layers at the producer rate.
inline constexpr std::uint32_t frame_interval_ms = 25;
constexpr bool popup_frame_due( bool title_active, bool title_input, bool worker_running,
                                std::uint32_t since_present_ms )
{
    return title_active && !title_input && worker_running && since_present_ms >= frame_interval_ms;
}

// Bound only for the duration of the isolated worker's driving shot.
inline safe_reference<vehicle> cruise_vehicle;
} // namespace fp3d_menu

#endif // CATA_SRC_FP3D_MENU_DEMO_H
