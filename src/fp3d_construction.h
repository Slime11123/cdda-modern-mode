#pragma once
#ifndef CATA_SRC_FP3D_CONSTRUCTION_H
#define CATA_SRC_FP3D_CONSTRUCTION_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "type_id.h"
#include "fp3d_scene.h"
#include "fp3d_crafting.h"
#include "coordinates.h"
struct construction;
class avatar;
class map;
namespace fp3d_targeting
{
struct target;
}
namespace fp3d_construction
{
struct project {
    construction_group_str_id id;
    std::string name;
    std::string category;
    std::string tile;
};
// The authority retains identities and the exact map state. Only translated labels, offsets,
// and row indices leave it; a peer never supplies terrain, construction, or component ids.
struct peer_site {
    tripoint_abs_ms origin, position;
    construction_str_id stage;
    std::string terrain, furniture;
    int progress = -1;
    std::string label, warning, faction;
    bool name_vehicle = false, facing = false, rotate = false, wiring = false;
    std::vector<std::vector<std::string>> labels, keys;
};
struct peer_decision {
    std::vector<int> choices;
    int degrees = 0, quarter_turns = 0;
    std::string vehicle_name;
    bool include_wiring = false, confirmed = false;
};
std::vector<peer_site> nearby_sites( avatar &who, map &here, const construction_group_str_id &group );
bool build_at_offer( avatar &who, map &here, const peer_site &offer, const peer_decision &decision );
std::vector<project> catalogue();
// Optional crafter adds native material/tool/knowledge checks, before choosing a site.
std::string details( const construction_group_str_id &group, avatar *crafter = nullptr );
std::vector<fp3d_crafting::detail_row> details_with_icons( const construction_group_str_id &group,
        avatar &crafter );
// Implemented beside the native menu so its private legality checks are reused.
bool begin( const construction_group_str_id &group );
// Main-thread handoff after 3D site selection. begin() owns the initial faction
// confirmation; this rechecks the selected site and uses native consumption.
bool start( const construction_str_id &project, const fp3d_targeting::target &target,
            unsigned furniture_turns = 0, std::optional<int> appliance_degrees = std::nullopt,
            std::optional<std::string> vehicle_name = std::nullopt );
// Read-only legality check shared by the preview and its final position confirmation.
bool preview_allowed( avatar &you, map &here, const construction &project,
                      const fp3d_targeting::target &target );
// Single-cell completed terrain, without changing the map or running post-effects.
std::optional<fp3d_snapshot::cell> terrain_preview( const construction &project,
        const tripoint_abs_ms &position );
// Owned placement display, including a direction marker for conditional excavation.
fp3d_scene::blueprint placement_preview( const construction &project,
        const tripoint_abs_ms &position, bool valid );
// Only selects a native validated position; never consumes resources or starts work.
std::optional<tripoint_bub_ms> choose( const std::map<tripoint_bub_ms, const construction *>
                                       &valid, unsigned &furniture_turns );
}
#endif
#endif
