#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "fp3d_hud.h"
#include "fp3d_vehicle_panel.h"

namespace fp3d_quick_menu
{
struct entry;
}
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
    // Zero if the server offers no map navigation at this station.
    int autodrive_kmh = 0;
    bool navigating = false;

    std::optional<int> flight_row( bool up ) const;
    std::vector<fp3d_quick_menu::entry> device_choices( bool wheel ) const;
    bool read( const JsonObject &hud, fp3d_hud::data &data );
};

// The dashboard binds a press to exactly the occupied station/version. A
// tap still asks the host for the control action, while a hold only opens UI.
class dashboard_interact_press
{
    public:
        using clock = std::chrono::steady_clock;
        enum class result { none, control, devices };
        result update( const vehicle_dashboard &dash, int camera, bool ready, bool pressed,
                       bool held, bool released, clock::time_point now, std::chrono::milliseconds delay ) {
            if( !ready || !dash.vehicle_id ) {
                reset();
                return result::none;
            }
            if( pressed && !pending ) {
                pending = press{ dash.vehicle_id, dash.revision, camera, now };
            }
            if( !pending || pending->vehicle != dash.vehicle_id ||
                pending->revision != dash.revision || pending->camera != camera ) {
                reset();
                return result::none;
            }
            // Release also covers events delivered together in one slow frame.
            if( released || held ) {
                if( now - pending->started >= delay ) {
                    reset();
                    return result::devices;
                }
                if( released ) {
                    reset();
                    return result::control;
                }
            } else {
                reset();
            }
            return result::none;
        }

        void reset() {
            pending.reset();
        }
    private:
        struct press {
            std::uint64_t vehicle;
            std::uint64_t revision;
            int camera;
            clock::time_point started;
        };
        std::optional<press> pending;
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
    static constexpr std::size_t link_page_size = 32;
    std::uint64_t link_assignment = 0;
    std::size_t link_first = 0;
    std::vector<socket> sockets;
    bool turn_link_page( const avatar &viewer, std::uint64_t from, bool forward );
    void publish_links( const avatar &viewer, map &area, JsonOut &out );
    bool connect( avatar &viewer, map &area, std::uint64_t choice );
    vehicle_dashboard current;
    std::optional<fp3d_interaction::vehicle_panel_target> station;
    void publish( avatar &viewer, map &area, JsonOut &out, const fp3d_hud::data &hud );
    bool execute( avatar &viewer, map &area, std::uint64_t vehicle_id,
                  std::uint64_t revision, int row );
};
}
