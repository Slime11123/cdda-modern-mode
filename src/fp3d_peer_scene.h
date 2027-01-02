#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <string>
#include <vector>

#include "coords_fwd.h"

namespace fp3d_iris
{
struct block_light_source;
}

namespace fp3d_snapshot
{
struct scene_snapshot;
float vegetation_height( const std::string &id );
float peer_actor_scale( bool character );
}

namespace fp3d_multiplayer
{
struct peer_pose;
struct creature_pose;
struct peer_view;
struct peer_map;
// Rendering only. Target selection and the minimap still require the current visibility mask.
bool draw_creature_in_view( const peer_view &view, const creature_pose &actor,
                            const peer_pose *eye = nullptr );
void prepare_peer_terrain( peer_map &terrain, const std::vector<std::pair<int, int>> &changes,
                           bool full ) noexcept;
std::vector<fp3d_iris::block_light_source> peer_sky_exposure(
    const fp3d_snapshot::scene_snapshot &scene );
float player_sprite_height( int posture );
bool update_peer_offsets( fp3d_snapshot::scene_snapshot &scene, const peer_view &view,
                          const std::vector<peer_pose> &display, bool *appearance_changed = nullptr );

// The client has no simulation map. All mutable contents must come from this viewer.
fp3d_snapshot::scene_snapshot capture_peer_scene( const peer_view &view,
        const std::vector<peer_pose> &display, bool overhead,
        fp3d_snapshot::scene_snapshot *previous = nullptr );
}

namespace fp3d_compositor
{
void set_peer_session( bool joined, bool blocked );
bool peer_world();
bool host_has_sprite( std::uint64_t entity, const tripoint_abs_ms &position );
bool present_peer_scene( const fp3d_multiplayer::peer_view &view,
                         const std::vector<fp3d_multiplayer::peer_pose> &display );
std::optional<std::pair<int, int>> project_world( double x, double y, int z, float height );
std::optional<std::pair<int, int>> project_peer( double x, double y, int z, float height );
}
