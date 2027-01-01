#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_RENDERER_H
#define CATA_SRC_FP3D_PLAYER_RENDERER_H

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fp3d_geometry.h"
#include "fp3d_gpu_mesh.h"
#include "fp3d_gpu_textured.h"
#include "fp3d_player_model.h"
#include "fp3d_player_playback.h"

namespace fp3d_player_model
{

struct player_frame_stamp {
    std::uint64_t instance = 0;
    std::uint64_t poses = 0;
    std::uint64_t iris_geometry_builds = 0;
    std::uint64_t iris_geometry_reuses = 0;
    std::uint32_t full_triangles = 0;
    std::uint32_t view_triangles = 0;
};

struct player_display {
    float scale = 1.f;
    bool outline = true;
    float pixels_per_meter = 0.f;
};

enum class avatar_hand { left, right };

// Camera-space grips, independent of world yaw, model scale and camera clipping.
struct hand_view {
    fp3d_gpu_camera_math::matrix4 projection;
    vec3 right;
    vec3 left;
    float yaw = 0.f;
    float pitch = 0.f;
    float roll = 0.f;
    float bow_draw = 0.f;
    float support_roll = 0.f;
    float swing_pitch = 0.f;
    bool left_grip = false;
    bool paired_melee = false;
    bool prop = false;

    fp3d_gpu_camera_math::matrix4 arm_projection( avatar_hand side ) const;
};

// Visual calibration data for a future held model. A support grip can supply
// the target for two-hand IK. Per-model overrides are relative to these grips.
struct weapon_attachment_profile {
    avatar_hand mounting_hand = avatar_hand::right;
    node_transform primary_grip;
    std::optional<node_transform> support_grip;
    std::optional<node_transform> player_model_offset;
};

struct iris_toon {
    std::array<float, 4> shade_shift{};
    std::array<float, 4> rim_power{};
    // Enabled, highlight transition width, rim lift, textured shade.
    std::array<float, 4> params{};
};

struct iris_draw {
    fp3d_gpu::indexed_draw geometry;
    SDL_GPUTextureSamplerBinding albedo;
    SDL_GPUTextureSamplerBinding normal;
    SDL_GPUTextureSamplerBinding specular;
    float cutoff;
    Uint32 distant_first_index;
    Uint32 distant_count;
    bool distant_color = false;
    std::array<float, 3> anchor{};
    iris_toon toon{};
};

class player_renderer
{
    public:
        explicit player_renderer( SDL_GPUDevice *device );
        ~player_renderer();
        void preload( const std::string &selection );
        void advance_preload( const std::string &selection );

        bool update( const std::string &selection, const locomotion_input &motion, const face_view &face,
                     const secondary_view &secondary, const placement_frame &placement,
                     const player_display &display = {},
                     std::optional<player_action> preview_action = std::nullopt,
                     std::optional<activity_action> preview_activity = std::nullopt );
        void reload_selection( bool populate_disk = false );
        bool selection_ready() const;
        bool activity_available( activity_action action ) const;
        const std::string &load_error() const;
        float rest_height() const;
        const model *active_resource() const;
        model_features features() const;
        // Current hand in renderer axes relative to the avatar's feet, before placement and display scale.
        std::optional<matrix4> hand_attachment( avatar_hand hand ) const;
        void select_held_item( const std::string &id, std::optional<bool> two_handed = std::nullopt );
        void append_held_mesh( fp3d_geometry::mesh &out, const hand_view *view = nullptr ) const;
        std::optional<hand_view> first_person_hands( float aspect, float strike, bool thrust,
                bool aiming, bool moving, Uint64 now ) const;
        void reset_playback();
        player_frame_stamp frame_stamp() const;
        bool has_transparent_materials() const;
        bool iris_uses_native_materials() const;
        bool camera_intersects( const fp3d_gpu_camera_math::matrix4 &camera, const vec3 &position ) const;
        std::array<float, 4> history_screen_bounds( const fp3d_gpu_camera_math::matrix4 &camera,
                const vec3 &position, Uint32 width, Uint32 height ) const;
        bool draw( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass,
                   const fp3d_gpu_camera_math::matrix4 &camera, fp3d_gpu::directional_light light,
                   const fp3d_gpu::atmosphere_uniforms &atmosphere, const fp3d_gpu::shadow_maps &shadows,
                   const vec3 &position, bool transparent,
                   const std::function<bool( float )> &draw_world_behind = {},
                   SDL_GPUTextureFormat color_format = fp3d_gpu::scene_target::color_format(),
                   bool outline_only = false, float opacity = 1.f, bool replay_opaque = false,
                   bool linear_iris_color = false, std::optional<avatar_hand> hand = std::nullopt );
        bool draw_shadow( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass,
                          const fp3d_gpu_camera_math::matrix4 &camera, const vec3 &position );
        bool prepare_iris_geometry( SDL_GPUCommandBuffer *commands, const vec3 &position, Uint32 packed_light );
        bool prepare_iris_hands( SDL_GPUCommandBuffer *commands, Uint32 packed_light );
        // A successful submission makes the prepared streams available to future commands.
        void iris_geometry_submitted();
        // Supplying a camera requests sorted color BLEND draws instead of shadow coverage.
        std::vector<iris_draw> iris_draws( bool transparent = false,
                                         const fp3d_gpu_camera_math::matrix4 *camera = nullptr,
                                         const vec3 &position = {},
                                         std::optional<avatar_hand> hand = std::nullopt ) const;

    private:
        struct pose_bounds {
            vec3 center;
            vec3 extent;
            float world_outline;
            float screen_outline;
        };
        std::optional<pose_bounds> animated_bounds( const vec3 &position ) const;
        struct state;
        std::unique_ptr<state> state_;
};

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_RENDERER_H
