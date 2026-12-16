#pragma once
#ifndef CATA_SRC_FP3D_MONSTER_HIT_H
#define CATA_SRC_FP3D_MONSTER_HIT_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "fp3d_snapshot.h"

namespace fp3d_monster_hit
{
using clock = std::chrono::steady_clock;
inline constexpr auto duration = std::chrono::milliseconds( 160 );

// Realtime actors can share a tile. Turn-based sprites have a stable native
// variation roll instead of an entity ID.
struct identity {
    std::uint64_t entity;
    std::optional<unsigned> roll;

    bool matches( const fp3d_snapshot::sprite &image ) const {
        return image.kind == fp3d_snapshot::sprite_kind::monster &&
               ( image.creature_entity_id ? image.creature_entity_id == entity :
                 roll && image.monster_sprite_roll == roll );
    }
};

struct flash {
    identity actor;
    clock::time_point until;
    std::optional<fp3d_snapshot::sprite> last_visible;
    bool pending = true;
};
inline std::vector<flash> active;

inline void expire( clock::time_point now )
{
    active.erase( std::remove_if( active.begin(), active.end(), [&]( const flash &hit ) {
        return hit.until <= now;
    } ), active.end() );
}

inline void begin_frame( clock::time_point now )
{
    expire( now );
    for( auto &hit : active ) {
        if( hit.pending ) {
            hit.until = now + duration;
            hit.pending = false;
        }
    }
}

inline void start( identity actor, const fp3d_snapshot::scene_snapshot &scene, bool killed,
                   clock::time_point now )
{
    expire( now );
    // A slow turn may outlast the entire flash. Start its display clock at
    // the next world frame, but discard stale events after a long pause.
    flash hit{ actor, now + std::chrono::seconds( 1 ), std::nullopt };
    if( killed ) {
        // The actor may disappear before the next frame. Only use a previously visible pose.
        const auto found = std::find_if( scene.sprites.begin(), scene.sprites.end(),
        [&]( const auto &image ) { return actor.matches( image ); } );
        if( found == scene.sprites.end() ) {
            return;
        }
        hit.last_visible = *found;
    }
    for( auto &prior : active ) {
        if( actor.entity == prior.actor.entity && actor.roll == prior.actor.roll ) {
            prior = std::move( hit );
            return;
        }
    }
    if( active.size() >= 256 ) {
        active.erase( active.begin() );
    }
    active.push_back( std::move( hit ) );
}
} // namespace fp3d_monster_hit

namespace fp3d_compositor
{
void record_monster_hit( fp3d_monster_hit::identity actor, bool killed );
}
#endif
