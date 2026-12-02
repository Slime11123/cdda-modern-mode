#pragma once
#ifndef CATA_SRC_FP3D_VRM_RETARGET_H
#define CATA_SRC_FP3D_VRM_RETARGET_H

#include "fp3d_vrm_animation.h"

namespace fp3d_vrm
{

inline constexpr std::uint32_t retarget_algorithm_version = 1;
inline constexpr unsigned retarget_sample_rate = 30;
inline constexpr float retarget_foot_lock_meters = .04f;

unsigned retarget_frame_count( float clip_duration );

struct retargeted_pose {
    std::vector<vec4> rotations;
    vec3 hips_translation{};
};

struct retargeted_clip {
    float duration = 0.f;
    bool loops = true;
    std::vector<retargeted_pose> frames;
};

struct retargeted_animations {
    std::uint32_t hips = 0;
    std::vector<std::uint32_t> nodes;
    std::array<retargeted_clip, player_action_names.size()> clips;
};

struct animation_sample {
    player_action action = player_action::idle;
    float time = 0.f;
};

retargeted_animations retarget_player_animations( const model &target, const animation_library &source );
void apply_player_animation( instance &avatar, const retargeted_animations &library,
                             animation_sample sample, std::optional<animation_sample> next = std::nullopt,
                             float blend = 0.f );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_RETARGET_H
