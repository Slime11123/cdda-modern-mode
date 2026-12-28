#pragma once
#ifndef CATA_SRC_FP3D_ATLAS_SAMPLING_H
#define CATA_SRC_FP3D_ATLAS_SAMPLING_H

// The SDL wrapper is compiled with TILES alone, even in an FP3D build.
#if defined(TILES)
struct SDL_Renderer;

namespace fp3d_materials
{
// A sprite sheet is shared with the 2D map. Request point sampling only
// while copying sprites into the 3D atlas on this renderer.
class atlas_copy_scope
{
    public:
        explicit atlas_copy_scope( SDL_Renderer *renderer ) : previous( active ) {
            active = renderer;
        }
        ~atlas_copy_scope() {
            active = previous;
        }
        static bool copying( SDL_Renderer *renderer ) {
            return active && active == renderer;
        }
    private:
        inline static thread_local SDL_Renderer *active = nullptr;
        SDL_Renderer *previous;
};
}
#endif
#endif
