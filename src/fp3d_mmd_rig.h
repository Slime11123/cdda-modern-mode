#pragma once
#ifndef CATA_SRC_FP3D_MMD_RIG_H
#define CATA_SRC_FP3D_MMD_RIG_H

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fp3d_mmd_model.h"
#include "fp3d_player_expression.h"

namespace mmd
{
struct VmdMotion;
}

namespace fp3d_mmd
{
struct bone_description {
    std::string name;
    std::optional<std::uint32_t> parent;
    std::array<float, 3> position{};
    std::optional<std::array<float, 3>> fixed_axis;
    std::optional<std::array<std::array<float, 3>, 3>> local_basis;
};

struct rig_description {
    std::vector<bone_description> bones;
    std::map<std::string, std::uint32_t, std::less<>> humanoid;
    std::vector<std::size_t> leg_ik;
    std::array<std::optional<std::uint32_t>,
        static_cast<unsigned>( fp3d_player_model::expression_semantic::count )> expressions;
    float meters_per_unit = 1.f;
    bool physics_available = false;
    std::vector<std::uint32_t> soft_vertices;
};

rig_description describe_rig( const mmd::PmxModel &model );
bool valid_cached_rig( const mmd::PmxModel &model, const rig_description &rig );

struct bone_pose {
    std::array<float, 4> rotation{ 0.f, 0.f, 0.f, 1.f };
    std::array<float, 3> translation{};
};

struct material_pose {
    std::array<float, 4> diffuse{};
    std::array<float, 4> edge_color{};
    std::array<float, 4> texture_multiply{};
    std::array<float, 4> texture_add{};
    std::array<float, 4> sphere_multiply{};
    std::array<float, 4> sphere_add{};
    std::array<float, 4> toon_multiply{};
    std::array<float, 4> toon_add{};
    float edge_size = 0.f;
};

struct rig_pose {
    struct soft_vertex {
        std::uint32_t slot;
        std::array<float, 3> position;
        std::array<float, 3> normal;
    };
    std::vector<bone_pose> bones;
    std::vector<float> morph_weights;
    std::vector<material_pose> materials;
    std::vector<soft_vertex> soft_vertices;
    std::uint64_t ik_steps = 0;
    bool ik_budget_exceeded = false;
    unsigned physics_bodies = 0;
    unsigned physics_joints = 0;
    unsigned physics_soft_bodies = 0;
    unsigned physics_steps = 0;
    float physics_ms = 0.f;
};

// The PMX physics solver uses the original file axes; rendered PMX meshes
// reflect X before applying the same heading as other player models.
constexpr float render_axis_sign( unsigned axis )
{
    return axis == 0 ? -1.f : 1.f;
}

struct physics_frame {
    std::array<float, 3> wind{};
    float seconds = 0.f;
    unsigned quality = 0;
    bool reset = false;
};

struct morph_control {
    std::uint32_t index = 0;
    float weight = 0.f;
};

inline constexpr std::size_t vmd_file_limit = 16 * 1024 * 1024;

struct motion_clip {
    std::shared_ptr<const mmd::VmdMotion> source;
    float duration = 0.f;
};

motion_clip parse_motion( std::string_view bytes );
motion_clip normalize_motion( mmd::VmdMotion motion );

struct humanoid_motion {
    std::vector<std::string> roles;
    std::vector<std::vector<bone_pose>> frames;
};

humanoid_motion sample_humanoid_motion( const motion_clip &motion );

struct bone_control {
    std::uint32_t node = 0;
    bone_pose transform;
    bool use_local_basis = false;
    bool additive = false;
    float weight = 1.f;
    bool rotation_only = false;
    bool translation_only = false;
};

class pose_evaluator
{
    public:
        pose_evaluator( std::shared_ptr<const mmd::PmxModel> model,
                        std::shared_ptr<const rig_description> rig );
        ~pose_evaluator();

        void use_motion( std::shared_ptr<const mmd::VmdMotion> motion );
        const rig_pose &evaluate( float frame, const std::vector<bone_control> &controls = {},
                                  const std::vector<morph_control> &morphs = {},
                                  const physics_frame &physics = {}, bool use_leg_fk = false );

    private:
        struct state;
        std::unique_ptr<state> state_;
};
} // namespace fp3d_mmd

#endif // CATA_SRC_FP3D_MMD_RIG_H
