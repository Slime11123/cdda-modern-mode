#pragma once
#ifndef CATA_SRC_FP3D_FSR2_SDL_H
#define CATA_SRC_FP3D_FSR2_SDL_H

#include <memory>

struct SDL_GPUDevice;

namespace fp3d_upscale
{
struct frame;
} // namespace fp3d_upscale

namespace fp3d_fsr2
{
bool compiled();
bool supported( SDL_GPUDevice *device );

class context
{
    public:
        context();
        ~context();
        context( const context & ) = delete;
        context &operator=( const context & ) = delete;

        // Record into the supplied SDL command buffer, outside render/copy
        // passes. Textures remain owned by the caller. A failed dispatch can
        // leave partial GPU work recorded; its output must not be presented.
        bool dispatch( const fp3d_upscale::frame &frame );
        void reset();

    private:
        struct state;
        std::unique_ptr<state> state_;
};
} // namespace fp3d_fsr2

#endif // CATA_SRC_FP3D_FSR2_SDL_H
