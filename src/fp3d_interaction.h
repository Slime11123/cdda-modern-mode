#pragma once
#ifndef CATA_SRC_FP3D_INTERACTION_H
#define CATA_SRC_FP3D_INTERACTION_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include "action.h"
#include "fp3d_targeting.h"
#include "fp3d_quick_menu.h"
class avatar;
class map;
class activity_actor;
class JsonValue;
namespace fp3d_interaction
{
struct request {
    action_id action = ACTION_NULL;
    std::optional<tripoint_bub_ms> position;
    bool quick_pickup = false;
    bool targeted_pickup = false;
    bool targeted_melee = false;
};
bool valid( const fp3d_targeting::target &target, const avatar &you, const map &here );
bool context_visible( const tripoint_bub_ms &position, const avatar &you, const map &here );
std::optional<fp3d_targeting::target> tile_target( const tripoint_bub_ms &position,
        const avatar &you, const map &here );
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
bool quick_pickup( avatar &you, map &here, const tripoint_bub_ms &position,
                   bool targeted = false );
std::vector<fp3d_quick_menu::entry> context_2d_entries( const tripoint_bub_ms &position,
        const avatar &you, const map &here, const fp3d_targeting::target *picked = nullptr );
const fp3d_quick_menu::entry *default_context_entry( const std::vector<fp3d_quick_menu::entry> &choices );
std::optional<request> resolve_2d_choice( const fp3d_quick_menu::entry &choice,
        const tripoint_bub_ms &position, avatar &you, map &here,
        const fp3d_targeting::target *picked = nullptr );
// The native destination activity submits its revalidated action at arrival.
std::optional<request> take_2d_arrival();
std::unique_ptr<activity_actor> deserialize_2d_interaction( JsonValue &data );
}
#endif
#endif
