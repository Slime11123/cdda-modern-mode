#pragma once
#ifndef CATA_SRC_FP3D_VRM_SECONDARY_H
#define CATA_SRC_FP3D_VRM_SECONDARY_H

#include "fp3d_vrm_pose.h"

namespace fp3d_vrm
{

class secondary_motion
{
    public:
        void initialize( const model &resource );
        void clear_frame_pose( instance &avatar );
        void reset();
        void apply( instance &avatar, std::uint64_t now, const secondary_view &view );

        std::size_t spring_count() const;
        std::size_t constraint_count() const;
        float spring_displacement() const;

    private:
        struct spring_state {
            spring_joint joint;
            std::size_t chain;
            vec3 rest_tail;
            vec4 base_rotation{};
            vec3 current{};
            vec3 previous{};
            vec4 presented_delta{ 0.f, 0.f, 0.f, 1.f };
            bool seeded = false;
        };

        struct saved_rotation {
            std::uint32_t node;
            vec4 rotation;
        };

        const matrix4 &world( const instance &avatar, std::uint32_t node );
        void invalidate( std::uint32_t node );
        void constrain( instance &avatar, const constraint &binding );
        void simulate( instance &avatar, spring_state &state, bool advance, const vec3 &translation,
                       float yaw_change, const vec4 &world_to_model, const vec3 &wind, bool publish );

        matrix4 orientation_{};
        std::vector<std::vector<std::uint32_t>> children_;
        std::vector<matrix4> world_;
        std::vector<bool> valid_world_;
        std::vector<std::uint32_t> work_;
        std::vector<saved_rotation> rotations_;
        std::vector<constraint> constraints_;
        std::vector<spring_state> springs_;
        std::optional<std::uint64_t> previous_tick_;
        std::optional<std::array<int, 3>> previous_tile_;
        std::optional<std::array<double, 2>> previous_position_;
        vec3 pending_translation_{};
        float previous_heading_ = 0.f;
        float pending_heading_ = 0.f;
        float accumulator_ = 0.f;
        float max_displacement_ = 0.f;
        bool pose_applied_ = false;
};

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_SECONDARY_H
