#pragma once
#ifndef CATA_SRC_FP3D_VRM_RETARGET_H
#define CATA_SRC_FP3D_VRM_RETARGET_H

#include <functional>

#include "fp3d_player_activity_playback.h"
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

struct retargeted_activity_bank {
    std::uint32_t hips = 0;
    std::vector<std::uint32_t> nodes;
    std::vector<std::uint8_t> upper_body;
    std::vector<retargeted_clip> clips;
};

struct retargeted_activities {
    std::array<std::optional<retargeted_activity_bank>, activity_banks.size()> banks;
    fp3d_player_model::activity_durations durations{};
};

using fp3d_player_model::animation_sample;
using fp3d_player_model::activity_layers;

retargeted_animations retarget_player_animations( const model &target, const animation_library &source );
retargeted_activity_bank retarget_activity_animations( const model &target,
        const activity_animation_bank &source, activity_action first );
void apply_player_animation( instance &avatar, const retargeted_animations &library,
                             animation_sample sample, std::optional<animation_sample> next = std::nullopt,
                             float blend = 0.f );
using activity_bone_visitor = std::function<void( std::uint32_t, const vec4 &,
                              const std::optional<vec3> &, float )>;
void visit_activity_pose( const retargeted_activities &library, const activity_layers &layers,
                          const activity_bone_visitor &visit );
void apply_activity_pose( instance &avatar, const retargeted_activities &library,
                          const activity_layers &layers );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_RETARGET_H
