#pragma once
#ifndef CATA_SRC_FP3D_MMD_ACTIONS_H
#define CATA_SRC_FP3D_MMD_ACTIONS_H

#include "fp3d_mmd_rig.h"
#include "fp3d_player_model_loader.h"
#include "fp3d_player_playback.h"

namespace fp3d_player_model
{

using vmd_actions = std::array<fp3d_mmd::motion_clip, player_action_names.size()>;

vmd_actions read_vmd_actions( const model_catalog &catalog, const std::string &selection,
                              std::string *fingerprint = nullptr, const std::filesystem::path &cache = {},
                              bool populate_disk = false );
unsigned apply_vmd_actions( const vmd_actions &motions, const model &target,
                            fp3d_vrm::retargeted_animations &animations );

// Convert east/up/south airflow to the PMX physics solver's axes.
vec3 pmx_local_airflow( const vec3 &world_airflow, float heading );

class mmd_action_player
{
    public:
        mmd_action_player( std::shared_ptr<const model> resource,
                           std::shared_ptr<const fp3d_vrm::retargeted_animations> shared, vmd_actions custom );

        const fp3d_mmd::rig_pose &evaluate( animation_sample sample, const face_view &face = {},
                                           std::uint64_t now = 0,
                                           const fp3d_mmd::physics_frame &physics = {},
                                           const fp3d_vrm::retargeted_activities *activities = nullptr,
                                           const activity_layers &layers = {} );
        const fp3d_mmd::rig_pose &evaluate( const playback_pose &playback, const face_view &face,
                                           std::uint64_t now, const secondary_view &secondary = {},
                                           const fp3d_vrm::retargeted_activities *activities = nullptr,
                                           const activity_layers &layers = {} );
        void reset_physics_clock();
        bool uses_vmd( player_action action ) const;
        float duration( player_action action ) const;

    private:
        instance common_pose_;
        std::shared_ptr<const fp3d_vrm::retargeted_animations> shared_;
        vmd_actions custom_;
        fp3d_mmd::pose_evaluator evaluator_;
        std::optional<std::uint32_t> motion_root_;
            std::vector<fp3d_mmd::bone_control> standing_arms_;
        std::vector<fp3d_mmd::bone_control> controls_;
        std::vector<fp3d_mmd::morph_control> expressions_;
        blink_clock blink_;
        std::optional<std::uint64_t> previous_tick_;
        fp3d_mmd::rig_pose presented_;
        fp3d_mmd::rig_pose transition_;
};

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_MMD_ACTIONS_H
