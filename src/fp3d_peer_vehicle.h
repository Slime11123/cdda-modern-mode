#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "fp3d_hud.h"
#include "fp3d_vehicle_panel.h"

class avatar;
class JsonObject;
class JsonOut;
class map;
class player_activity;
class item_location;

namespace fp3d_multiplayer
{
bool check_peer_vehicle_job( avatar &you, map &here, player_activity &work, bool requirements );

struct vehicle_device {
    std::string action;
    std::string label;
    bool enabled;

    bool operator==( const vehicle_device &other ) const {
        return enabled == other.enabled && action == other.action && label == other.label;
    }
};

struct vehicle_dashboard {
    std::uint64_t vehicle_id = 0;
    std::uint64_t revision = 0;
    bool controls = false;
    std::vector<vehicle_device> devices;

    bool read( const JsonObject &hud, fp3d_hud::data &data );
};

enum class cable_action { none, connect, disconnect, loose_end };
cable_action peer_cable_action( const avatar &viewer, const item_location &loc );
bool valid_peer_link( const avatar &viewer );

struct vehicle_session {
    struct socket {
        tripoint_abs_ms position;
        point_rel_ms mount;
        std::uint64_t chassis;
        std::uint64_t part;
        enum class kind { port, battery, towing, towed, charger, ups, solar, extend, detach };
        kind terminal;
        std::string name;
    };
    std::uint64_t link_assignment = 0;
    std::vector<socket> sockets;
    void publish_links( const avatar &viewer, map &area, JsonOut &out );
    bool connect( avatar &viewer, map &area, std::uint64_t choice );
    vehicle_dashboard current;
    std::optional<fp3d_interaction::vehicle_panel_target> station;
    void publish( avatar &viewer, map &area, JsonOut &out, const fp3d_hud::data &hud );
    bool execute( avatar &viewer, map &area, std::uint64_t vehicle_id,
                  std::uint64_t revision, int row );
};
}
