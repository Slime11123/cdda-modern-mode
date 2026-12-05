#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_RENDERER_H
#define CATA_SRC_FP3D_PLAYER_RENDERER_H

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fp3d_gpu_mesh.h"
#include "fp3d_gpu_textured.h"
#include "fp3d_player_model.h"
#include "fp3d_player_playback.h"

namespace fp3d_player_model
{

struct player_frame_stamp {
    std::uint64_t instance = 0;
    std::uint64_t poses = 0;
};

struct player_display {
    float scale = 1.f;
    bool outline = true;
};

enum class avatar_hand { left, right };

// Visual calibration data for a future held model. A support grip can supply
// the target for two-hand IK. Per-model overrides are relative to these grips.
struct weapon_attachment_profile {
    avatar_hand mounting_hand = avatar_hand::right;
    node_transform primary_grip;
    std::optional<node_transform> support_grip;
    std::optional<node_transform> player_model_offset;
};

struct iris_draw {
    fp3d_gpu::indexed_draw geometry;
    SDL_GPUTextureSamplerBinding albedo;
    SDL_GPUTextureSamplerBinding normal;
    SDL_GPUTextureSamplerBinding specular;
    float cutoff;
};

class player_renderer
{
    public:
        explicit player_renderer( SDL_GPUDevice *device );
        ~player_renderer();
        void preload( const std::string &selection );

        bool update( const std::string &selection, const locomotion_input &motion, const face_view &face,
                     const secondary_view &secondary, const placement_frame &placement,
                     const player_display &display = {},
                     std::optional<player_action> preview_action = std::nullopt,
                     std::optional<activity_action> preview_activity = std::nullopt );
        void reload_selection( bool populate_disk = false );
        bool selection_ready() const;
        const std::string &load_error() const;
        float rest_height() const;
        const model *active_resource() const;
        model_features features() const;
        // Current hand in renderer axes relative to the avatar's feet, before placement and display scale.
        std::optional<matrix4> hand_attachment( avatar_hand hand ) const;
        void reset_playback();
        player_frame_stamp frame_stamp() const;
        bool has_transparent_materials() const;
        bool draw( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass,
                   const fp3d_gpu_camera_math::matrix4 &camera, fp3d_gpu::directional_light light,
                   const fp3d_gpu::atmosphere_uniforms &atmosphere, const fp3d_gpu::shadow_maps &shadows,
                   const vec3 &position, bool transparent,
                   const std::function<bool( float )> &draw_world_behind = {},
                   SDL_GPUTextureFormat color_format = fp3d_gpu::scene_target::color_format(),
                   bool outline_only = false );
        bool draw_shadow( SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass,
                          const fp3d_gpu_camera_math::matrix4 &camera, const vec3 &position );
        bool prepare_iris_geometry( SDL_GPUCommandBuffer *commands, const vec3 &position, Uint32 packed_light );
        std::vector<iris_draw> iris_draws( bool transparent = false ) const;

    private:
        struct state;
        std::unique_ptr<state> state_;
};

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_RENDERER_H
