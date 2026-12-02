#pragma once
#ifndef CATA_SRC_FP3D_VRM_ANIMATION_H
#define CATA_SRC_FP3D_VRM_ANIMATION_H

#include <string_view>

#include "fp3d_vrm_model.h"

namespace fp3d_vrm
{

enum class player_action : unsigned { idle, walk, run, crouch_idle, crouch_walk, death, count };
inline constexpr std::array<std::string_view, static_cast<unsigned>( player_action::count )>
player_action_names{ "Idle", "Walk", "Run", "Crouch Idle", "Crouch Walk", "Death" };
inline constexpr std::string_view animation_bundle_file = "player-actions.glb";
inline constexpr std::string_view animation_bundle_sha256 =
    "ace66eae1046287b9855a1e03def44a82ef4f6307fa61f439089ac7d13173b67";
inline constexpr std::size_t animation_bundle_bytes = 1024 * 1024;

enum class track_kind : unsigned { rotation, translation };

struct animation_track {
    std::uint32_t node = 0;
    track_kind kind = track_kind::rotation;
    std::vector<float> times;
    std::vector<vec4> values;
};

struct animation_clip {
    std::vector<animation_track> tracks;
    float duration = 0.f;
    bool loops = true;
};

struct animation_library {
    model rig;
    std::array<animation_clip, player_action_names.size()> clips;
    std::string content_hash;
};

// Only the checksum-verified, self-contained animation bundle shipped with the game.
animation_library load_player_animations( std::string_view bytes );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_ANIMATION_H
