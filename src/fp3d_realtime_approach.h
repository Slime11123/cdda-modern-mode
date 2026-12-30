#pragma once
#ifndef CATA_SRC_FP3D_REALTIME_APPROACH_H
#define CATA_SRC_FP3D_REALTIME_APPROACH_H
#if defined(TILES) && defined(ENABLE_FP3D)

#include <optional>
#include <string>
#include <vector>
#include "character_id.h"
#include "fp3d_interaction.h"
#include "fp3d_inventory.h"
#include "player_activity.h"
#include "realtime_vehicle.h"

class game;
namespace fp3d_interaction
{
// Only copy the choice, never the menu's string pointers or widget state.
struct interaction_action {
    action_id action = ACTION_NULL;
    std::string command;

    interaction_action() = default;
    interaction_action( const fp3d_quick_menu::entry &entry ) :
        action( entry.action ), command( entry.command ? entry.command : "" ) {}
};

class target_binding
{
    public:
        target_binding( map &here, const fp3d_targeting::target &target );
        bool matches( const map &here, const fp3d_targeting::target &target,
                      const interaction_action &action ) const;
    private:
        ter_id terrain;
        furn_id furniture;
        std::optional<std::uint64_t> fixture_revision;
        bool vehicle_present = false;
        safe_reference<vehicle> chassis;
        int part = -1;
        std::uint64_t part_id = 0;
        int seat = -1;
        std::uint64_t seat_id = 0;
        int door = -1;
        std::uint64_t door_id = 0;
        std::optional<safe_reference<item>> object;
};

struct tile_interaction {
    fp3d_targeting::target target;
    interaction_action action;
    std::optional<character_id> person;
    bool short_interact = false;
    std::optional<fp3d_inventory::pickup_site> storage = std::nullopt;
    std::optional<target_binding> binding = std::nullopt;
};

// A tap can reach the broken staircase overhead even when the camera hits a wall.
std::optional<tile_interaction> climb_back_on_tap( const avatar &you, map &here );

// Resolve the rendered hit once against live objects before binding a tap or a hold.
std::optional<fp3d_targeting::target> realtime_camera_target( const map &here, const avatar &you,
        std::optional<fp3d_targeting::target> picked );
// Bind the seat beneath the rendered component, even when the ray hit a frame.
std::optional<realtime::cabin_destination> camera_cabin_destination( const map &here,
        const avatar &you, const fp3d_targeting::target &hit );
void add_cabin_actions( std::vector<fp3d_quick_menu::entry> &choices, const map &here,
                        const avatar &you, const tripoint_abs_ms &tile,
                        const std::optional<realtime::cabin_destination> &walk,
                        const std::optional<realtime::cabin_cargo> &cargo );
bool prefer_pickup_on_interact( const map &here, const fp3d_targeting::target &target );
// Revalidate the same camera hit for the hint and the live tap handler.
bool can_browse_on_tap( const avatar &you, const map &here, fp3d_targeting::target target );
bool creature_action( const interaction_action &entry );
int tile_action_reach( const interaction_action &entry );
bool vertical_approach( const avatar &actor, const fp3d_targeting::target &target,
                        const interaction_action &entry );
bool interaction_in_range( const avatar &actor, const map &here,
                           const fp3d_targeting::target &target, const interaction_action &entry );
std::optional<character_id> tile_npc( const fp3d_targeting::target &target );
std::optional<fp3d_targeting::target> current_target( const tile_interaction &interaction,
        game &owner, const avatar &actor, const map &here );
player_activity make_approach( const tile_interaction &interaction );
const tile_interaction *arrival_choice( const player_activity &job );
} // namespace fp3d_interaction
#endif
#endif
