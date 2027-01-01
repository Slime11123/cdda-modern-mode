#pragma once
#ifndef CATA_SRC_FP3D_VEHICLE_PANEL_H
#define CATA_SRC_FP3D_VEHICLE_PANEL_H

#include <cstdint>
#include <optional>
#include <vector>
#include "coordinates.h"
#include "safe_reference.h"

class avatar;
class map;
class vehicle;
class veh_menu;

namespace fp3d_interaction
{
enum class driving_action {
    none, take_control, cruise_up, cruise_down, cancel_cruise, ascend, descend,
    navigate, stop_navigation, speed_limit
};

bool navigating( const avatar &you );

// HUD menus follow the occupied driver station. A panel reached from
// outside remains tied to the original map position.
class vehicle_panel_target
{
    public:
        vehicle_panel_target( const avatar &you, map &here, const tripoint_bub_ms &tile, bool follow );
        vehicle *resolve( const avatar &you, map &here ) const;
        // Driving requests are revalidated at the next authority step.
        driving_action show( avatar &you, map &here, bool show_status, bool allow_driving = false ) const;
        bool build_device_menu( avatar &you, map &here, bool allow_driving, veh_menu &menu,
                                driving_action &result ) const;
        bool apply_driving_action( avatar &you, map &here, driving_action action ) const;
        bool can_start_driving( const avatar &you, map &here ) const;
        bool stop_driving( avatar &you, map &here ) const;
        tripoint_bub_ms position( const avatar &you, const map &here ) const;
    private:
        safe_reference<vehicle> chassis;
        tripoint_abs_ms origin;
        point_rel_ms mount;
        int parts = 0;
        int control = -1;
        int seat = -1;
        std::uint64_t control_id = 0;
        std::uint64_t seat_id = 0;
        bool follow_seat;
};
// Capture the candidate identities before the world advances. The live
// chooser must not substitute a new station at the same location.
std::vector<vehicle_panel_target> vehicle_panels( const avatar &you, map &here );
std::optional<vehicle_panel_target> choose_vehicle_panel( const avatar &you, map &here,
        const std::vector<vehicle_panel_target> &targets );
} // namespace fp3d_interaction

#endif // CATA_SRC_FP3D_VEHICLE_PANEL_H
