#pragma once

#include "fp3d_peer_view.h"
#include "fp3d_fast.h"
#include "fp3d_vehicle_renderer.h"

class vehicle;
struct vehicle_part;
class JsonObject;

namespace fp3d_snapshot
{
void capture_vehicle_root( fp3d_vehicle::vehicle_view &view, const vehicle *veh, bool realtime );
fp3d_vehicle::part_view capture_vehicle_part( const vehicle_part &part, int index_part,
        const tripoint_abs_ms &native_position );
}

namespace fp3d_multiplayer
{
// One visible sprite per physical mount, independent of rounded tile aliases.
std::vector<const fp3d_vehicle::part_view *> overhead_parts(
    const fp3d_vehicle::vehicle_view &car, bool aboard );

visible_vehicles capture_vehicles( const std::set<const vehicle *> &chassis,
                                   const visible_map &cells, int level, const visible_vehicles &previous );
std::vector<fp3d_net::motion> chassis_motion( const avatar &viewer, map &area, const peer_map &terrain );
void write_chassis_motion( JsonOut &out, const std::vector<fp3d_net::motion> &samples );
void write_vehicles( JsonOut &out, const visible_vehicles &previous, const visible_vehicles &cars,
                     bool full );
bool read_vehicles( const JsonObject &obj, int level, const visible_map &cells,
                    visible_vehicles &cars );
}
