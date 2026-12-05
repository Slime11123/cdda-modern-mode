#pragma once
#ifndef CATA_SRC_FP3D_VRM_ANIMATION_H
#define CATA_SRC_FP3D_VRM_ANIMATION_H

#include <string_view>

#include "fp3d_player_actions.h"
#include "fp3d_vrm_model.h"

namespace fp3d_vrm
{

using fp3d_player_model::player_action;
using fp3d_player_model::player_action_names;
using fp3d_player_model::activity_action;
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

struct activity_bank_definition {
    std::string_view file;
    std::string_view sha256;
    activity_action first;
    activity_action end;
};

inline constexpr std::array<activity_bank_definition, 3> activity_banks{ {
    { "activity-ual1.glb", "bb1b92c08b9cf4e4ec6406d2aa92f9f2f671095dc9822c368ee21108131282ad",
      activity_action::swim, activity_action::harvest },
    { "activity-ual2.glb", "b81843bf41196b739f9bb38a150623c942f6075112b0de64f7e6e49da70ceec2",
      activity_action::harvest, activity_action::standing_work },
    { "activity-mesh2motion.glb", "6cbf94992296fb937d532090248d9b9b99c556f69d7435766da6d871e55a308a",
      activity_action::standing_work, activity_action::count }
} };

struct activity_animation_bank {
    model rig;
    std::vector<animation_clip> clips;
    std::string content_hash;
};

// Only the checksum-verified, self-contained animation bundle shipped with the game.
animation_library load_player_animations( std::string_view bytes );
activity_animation_bank load_activity_animations( std::string_view bytes, std::size_t bank );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_ANIMATION_H
