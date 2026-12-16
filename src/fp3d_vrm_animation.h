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

inline constexpr std::array<activity_bank_definition, 12> activity_banks{ {
    { "activity-ual1.glb", "678e89949229decb092897d5b009b54466d84fec7a842b2a2203f4cd3882977d",
      activity_action::swim, activity_action::harvest },
    { "activity-ual2.glb", "b81843bf41196b739f9bb38a150623c942f6075112b0de64f7e6e49da70ceec2",
      activity_action::harvest, activity_action::standing_work },
    { "activity-mesh2motion.glb", "2aa2ba731a2a86d602ed2ef1941e1516b114c4f5291aa63cbc5ed6035f6ee812",
      activity_action::standing_work, activity_action::pick_up_low },
    { "activity-ual1-kneeling.glb", "780bb6bbf2edc7ae56821e16cf3489bc7339a65ded7d316b9aeea06ed0facbef",
      activity_action::pick_up_low, activity_action::nod_yes },
    { "activity-ual2-yes.glb", "5c9a8ea02deced682c00129190acf7f97685ae775e6b9bc1909dca0b46bfa745",
      activity_action::nod_yes, activity_action::unarmed_punch },
    { "activity-unarmed.glb", "1eb5d8e5e6c2a97280d6396527ee33416c67d11b881dfd69e34694fc30f0e497",
      activity_action::unarmed_punch, activity_action::throw_item },
    { "activity-everyday.glb", "a944659097e81cd74e0d5b8840caa264f56bdd1c2333d4a2fbfb0d6be6b898aa",
      activity_action::throw_item, activity_action::melee_stab },
    { "activity-kaykit-melee.glb", "4d5dfed2b225093156d928936539748fa14c37c1b32533fdcef56f81daf42a6d",
      activity_action::melee_stab, activity_action::sidearm_idle },
    { "activity-sidearm.glb", "2147f54e04615ff9a748fb87c3ac8023075a8085894a2cf132a9c23d5b9ca9a3",
      activity_action::sidearm_idle, activity_action::long_idle },
    { "activity-long.glb", "aa33c2fcbe231ef00e266f2b89f19bf7500deeb3bbfb75183ac433ba368182ba",
      activity_action::long_idle, activity_action::bow_aim },
    { "activity-archery.glb", "c6b84a360699aa89bed57b042989c92fb03447d08d4d927a476dfb4d481c3d68",
      activity_action::bow_aim, activity_action::crossbow_reload },
    { "activity-crossbow.glb", "cfa6fa6fa4b1ec83629293e1d62aa305582913beaa16b200f5ce38df591f047b",
      activity_action::crossbow_reload, activity_action::count }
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
