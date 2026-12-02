#pragma once
#ifndef CATA_SRC_FP3D_VRM_RENDERER_H
#define CATA_SRC_FP3D_VRM_RENDERER_H

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fp3d_gpu_mesh.h"
#include "fp3d_gpu_textured.h"
#include "fp3d_vrm_data.h"
#include "fp3d_vrm_playback.h"

namespace fp3d_vrm
{

struct secondary_view;
struct placement_frame;

struct face_view {
    // Target relative to the avatar's feet in game axes (east, up, south).
    std::optional<vec3> target;
    bool auto_blink = true;
    bool eye_tracking = true;
};

struct player_frame_stamp {
    std::uint64_t instance = 0;
    std::uint64_t poses = 0;
};

struct player_display {
    float scale = 1.f;
    bool outline = true;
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

        bool update( const std::string &selection, const locomotion_input &motion, const face_view &face,
                     const secondary_view &secondary, const placement_frame &placement,
                     const player_display &display = {},
                     std::optional<player_action> preview_action = std::nullopt );
        void reload_selection();
        bool selection_ready() const;
        const std::string &load_error() const;
        float rest_height() const;
        const model *active_resource() const;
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

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_RENDERER_H
