#pragma once
#ifndef CATA_SRC_FP3D_UPSCALE_BACKEND_H
#define CATA_SRC_FP3D_UPSCALE_BACKEND_H

#include <memory>
#include "fp3d_upscale_frame.h"
#include "fp3d_upscale_history.h"

namespace fp3d_upscale
{
enum class generation_result { failed, primed, generated };
struct framegen_camera {
    std::array<float, 3> position{};
    std::array<float, 3> up{};
    std::array<float, 3> right{};
    std::array<float, 3> forward{};
};
class backend
{
    public:
        backend();
        ~backend();
        backend( const backend & ) = delete;
        backend &operator=( const backend & ) = delete;

        bool available( method selected, SDL_GPUDevice *device );
        bool record( method selected, const frame &input );
        bool generation_available( SDL_GPUDevice *device );
        generation_result generate( const frame &input, SDL_GPUTexture *scene, SDL_GPUTexture *output,
                                    const framegen_camera &camera );
        void invalidate_generation();

    private:
        struct state;
        std::unique_ptr<state> state_;
};
} // namespace fp3d_upscale

#endif // CATA_SRC_FP3D_UPSCALE_BACKEND_H
