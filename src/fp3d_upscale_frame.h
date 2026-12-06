#pragma once
#ifndef CATA_SRC_FP3D_UPSCALE_FRAME_H
#define CATA_SRC_FP3D_UPSCALE_FRAME_H

#include <SDL3/SDL_gpu.h>

namespace fp3d_upscale
{

// The caller owns the active command buffer and every texture. Adapters record
// into this buffer, without submitting or presenting it. Color is HUD-free SDR
// RGBA8, depth is forward-Z D32, motion is RG16F in render pixels (previous
// minus current, unjittered); reactive is optional R8. Output is separate RGBA8.
struct frame {
    SDL_GPUDevice *device = nullptr;
    SDL_GPUCommandBuffer *command = nullptr;
    SDL_GPUTexture *color = nullptr;
    SDL_GPUTexture *depth = nullptr;
    SDL_GPUTexture *motion = nullptr;
    SDL_GPUTexture *reactive = nullptr;
    SDL_GPUTexture *output = nullptr;
    Uint32 render_width = 0;
    Uint32 render_height = 0;
    Uint32 output_width = 0;
    Uint32 output_height = 0;
    float jitter_x = 0.f;
    float jitter_y = 0.f;
    float near_plane = .2f;
    float far_plane = 1536.f;
    float vertical_fov = 1.f; // Radians
    float frame_ms = 16.67f;
    bool reset = true;
};

inline bool valid( const frame &value )
{
    return value.device && value.command && value.color && value.depth && value.motion &&
           value.output && value.output != value.color && value.output != value.depth &&
           value.output != value.motion && value.output != value.reactive &&
           value.render_width && value.render_height &&
           value.render_width <= value.output_width && value.render_height <= value.output_height &&
           value.near_plane > 0 && value.far_plane > value.near_plane &&
           value.vertical_fov > 0 && value.vertical_fov < 3.141593f && value.frame_ms > 0;
}

} // namespace fp3d_upscale
#endif // CATA_SRC_FP3D_UPSCALE_FRAME_H
