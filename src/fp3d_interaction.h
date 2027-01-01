#pragma once
#ifndef CATA_SRC_FP3D_INTERACTION_H
#define CATA_SRC_FP3D_INTERACTION_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <string_view>
#include <utility>
#include "action.h"
#include "fp3d_targeting.h"
#include "fp3d_quick_menu.h"
class Creature;
class avatar;
class map;
class activity_actor;
class JsonValue;
namespace fp3d_interaction
{
// Called inside a live menu. A seat-bound menu follows its controller mount.
bool show_live_vehicle_menu( avatar &you, map &here, const tripoint_bub_ms &position,
                             bool show_status, bool follow_seat );
struct request {
    action_id action = ACTION_NULL;
    std::optional<tripoint_bub_ms> position;
    bool quick_pickup = false;
    bool targeted_pickup = false;
    bool targeted_melee = false;
};
bool valid( const fp3d_targeting::target &target, const avatar &you, const map &here );
bool context_target_valid( const fp3d_targeting::target &target, const avatar &you, const map &here );
// Recheck a fixed piece of scenery when a realtime step crossed a tile
// between presentation and input. Never substitute a different target.
bool refresh_realtime_fixture( fp3d_targeting::target &target, const avatar &you, const map &here );
bool context_visible( const tripoint_bub_ms &position, const avatar &you, const map &here );
Creature *context_creature( const fp3d_targeting::target &target );
using sprite_pick = std::pair<tripoint_abs_ms, std::uint64_t>;
std::vector<fp3d_targeting::target> visible_sprite_targets( const std::vector<sprite_pick> &hits,
        const avatar &you, const map &here );
std::vector<fp3d_targeting::target> pointer_targets( const avatar &you, const map &here,
        const point *click = nullptr, bool *sprite_hit = nullptr );
std::optional<fp3d_targeting::target> tile_target( const tripoint_bub_ms &position,
        const avatar &you, const map &here, std::array<double, 2> fraction = { 0.5, 0.5 } );
// 3D directional actions are armed first, then confirmed by the active view.
bool begin_direction_selection( action_id action );
void cancel_direction_selection();
bool direction_selection_pending();
std::optional<action_id> direction_selection_action();
bool direction_selection_accepts( const fp3d_targeting::target &target, const avatar &you,
                                  const map &here );
std::optional<request> confirm_direction_selection(
    const std::optional<fp3d_targeting::target> &target, const avatar &you, const map &here,
    bool by_mouse );
std::string direction_selection_hint();

// Read-only single-monster predicate shared by hover and click.
bool can_quick_melee( const avatar &you, map &here, const tripoint_bub_ms &position );
// Runs at the native action boundary, never from the renderer or input resolver.
bool melee( avatar &you, map &here, const tripoint_bub_ms &position );
// Resolve and fire on the native game thread, preserving native ballistics.
bool fire( avatar &you, map &here );
std::array<fp3d_quick_menu::entry, 8> context_entries( const fp3d_targeting::target &target,
        const avatar &you, const map &here );
std::optional<request> resolve( const std::string &command,
                                const std::optional<fp3d_targeting::target> &target, avatar &you, map &here );
bool can_peek_window( const avatar &you, const map &here, const tripoint_bub_ms &position );
void smash_context_object( const tripoint_bub_ms &position );
fp3d_quick_menu::entry pulp_nearby_entry();
bool pulp_nearby( avatar &who, map &here, const tripoint_bub_ms &position );
bool execute_context_command( std::string_view command, const tripoint_bub_ms &position,
                              avatar &you, map &here, bool realtime );
bool has_pickup_storage( const map &here, const tripoint_bub_ms &p );
bool browse_pickup_target( const map &here, const tripoint_bub_ms &p );
bool vehicle_door_hit( const fp3d_targeting::target &target );
bool prefer_pickup_on_interact( const map &here, const fp3d_targeting::target &target );
bool quick_pickup( avatar &you, map &here, const tripoint_bub_ms &position,
                   bool targeted = false );
std::vector<fp3d_quick_menu::entry> context_2d_entries( const tripoint_bub_ms &position,
        const avatar &you, const map &here, const fp3d_targeting::target *picked = nullptr );
const fp3d_quick_menu::entry *default_context_entry( const std::vector<fp3d_quick_menu::entry> &choices,
        bool prefer_storage = false );
std::optional<request> resolve_2d_choice( const fp3d_quick_menu::entry &choice,
        const tripoint_bub_ms &position, avatar &you, map &here,
        const fp3d_targeting::target *picked = nullptr );
// The native destination activity submits its revalidated action at arrival.
std::optional<request> take_2d_arrival();
std::unique_ptr<activity_actor> deserialize_2d_interaction( JsonValue &data );
}
#endif
#endif
