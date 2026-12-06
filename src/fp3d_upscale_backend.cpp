#include "fp3d_upscale_backend.h"

#include <SDL3/SDL.h>
#if defined(CDDA_FSR2_SDL_ENABLED)
#include "fp3d_fsr2_sdl.h"
#endif
#if defined(CDDA_FSR3_D3D12_ENABLED)
#include "fp3d_fsr3_upscaler.h"
#include "fp3d_fsr3_fg.h"
#endif

namespace fp3d_upscale
{
struct backend::state {
#if defined(CDDA_FSR2_SDL_ENABLED)
    fp3d_fsr2::context fsr2;
#endif
#if defined(CDDA_FSR3_D3D12_ENABLED)
    fp3d_fsr3::upscaler fsr3;
    fp3d_fsr3_fg::generator fg;
#endif
};

backend::backend() = default;
backend::~backend() = default;

bool backend::available( method selected, SDL_GPUDevice *device )
{
#if defined(CDDA_FSR2_SDL_ENABLED)
    if( selected == method::fsr2 ) {
        return fp3d_fsr2::supported( device );
    }
#endif
#if defined(CDDA_FSR3_D3D12_ENABLED)
    if( selected == method::fsr3 ) {
        if( !state_ ) {
            state_ = std::make_unique<state>();
        }
        const bool ready = state_->fsr3.available( device );
        if( !ready ) {
            SDL_SetError( "%s", state_->fsr3.last_error() );
        }
        return ready;
    }
#endif
    ( void )selected;
    ( void )device;
    return SDL_SetError( "Requested FSR implementation was not enabled in this build" );
}

bool backend::record( method selected, const frame &input )
{
    if( !valid( input ) ) {
        return SDL_SetError( "Invalid common upscaler inputs" );
    }
    if( !state_ ) {
        state_ = std::make_unique<state>();
    }
#if defined(CDDA_FSR2_SDL_ENABLED)
    if( selected == method::fsr2 ) {
        return state_->fsr2.dispatch( input );
    }
#endif
#if defined(CDDA_FSR3_D3D12_ENABLED)
    if( selected == method::fsr3 ) {
        if( state_->fsr3.record( input ) ) {
            return true;
        }
        return SDL_SetError( "%s", state_->fsr3.last_error() );
    }
#endif
    ( void )selected;
    return SDL_SetError( "Requested FSR implementation was not enabled in this build" );
}
bool backend::generation_available( SDL_GPUDevice *device )
{
#if defined(CDDA_FSR3_D3D12_ENABLED)
    if( !state_ ) {
        state_ = std::make_unique<state>();
    }
    if( state_->fg.available( device ) ) {
        return true;
    }
    return SDL_SetError( "%s", state_->fg.last_error() );
#else
    ( void )device;
    return SDL_SetError( "FSR frame generation was not built" );
#endif
}

generation_result backend::generate( const frame &input, SDL_GPUTexture *scene, SDL_GPUTexture *output,
                                     const framegen_camera &camera )
{
#if defined(CDDA_FSR3_D3D12_ENABLED)
    if( state_ ) {
        const auto result = state_->fg.record( input, scene, output,
        { camera.position, camera.up, camera.right, camera.forward } );
        if( result == fp3d_fsr3_fg::outcome::generated ) {
            return generation_result::generated;
        }
        if( result == fp3d_fsr3_fg::outcome::primed ) {
            return generation_result::primed;
        }
        SDL_SetError( "%s", state_->fg.last_error() );
        return generation_result::failed;
    }
#else
    ( void )input;
    ( void )scene;
    ( void )output;
    ( void )camera;
#endif
    SDL_SetError( "FSR frame generation backend unavailable" );
    return generation_result::failed;
}

void backend::invalidate_generation()
{
#if defined(CDDA_FSR3_D3D12_ENABLED)
    if( state_ ) {
        state_->fg.invalidate();
    }
#endif
}
} // namespace fp3d_upscale
