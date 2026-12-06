#pragma once
#ifndef CATA_SRC_FP3D_FSR3_UPSCALER_H
#define CATA_SRC_FP3D_FSR3_UPSCALER_H

#include "fp3d_upscale_frame.h"

#include <SDL3/SDL.h>

#if defined(_WIN32) && __has_include(<ffx_api/ffx_upscale.h>)
#include <windows.h>
#include <ffx_api/ffx_upscale.h>
#include <ffx_api/dx12/ffx_api_dx12.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#endif

namespace fp3d_fsr3
{
// Call release before the SDL GPU device is destroyed. Keep one context per view
// so that an upscaled frame can use the previous frame's history.
class upscaler
{
    public:
        upscaler() = default;
        ~upscaler() {
            release();
        }
        upscaler( const upscaler & ) = delete;
        upscaler &operator=( const upscaler & ) = delete;

        const char *last_error() const {
            return error_;
        }

#if defined(_WIN32) && __has_include(<ffx_api/ffx_upscale.h>)
        bool available( SDL_GPUDevice *device ) {
            error_ = "";
            if( !interop( device ) ) {
                error_ = "FSR 3.1 needs the CDDA SDL D3D12 bridge";
                return false;
            }
            if( dll_ ) {
                return true;
            }
            const char *base = SDL_GetBasePath();
            if( !base ) {
                error_ = "FSR 3.1 cannot determine application directory";
                return false;
            }
            // Only load beside the executable; no current directory or PATH lookup.
            const auto path = std::filesystem::u8path( base ) / L"amd_fidelityfx_dx12.dll";
            dll_ = LoadLibraryExW( path.c_str(), nullptr,
                                   LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 );
            if( !dll_ ) {
                error_ = "AMD FidelityFX SDK 1.1.4 runtime is missing";
                return false;
            }
            create_ = reinterpret_cast<PfnFfxCreateContext>( GetProcAddress( dll_, "ffxCreateContext" ) );
            destroy_ = reinterpret_cast<PfnFfxDestroyContext>( GetProcAddress( dll_, "ffxDestroyContext" ) );
            dispatch_ = reinterpret_cast<PfnFfxDispatch>( GetProcAddress( dll_, "ffxDispatch" ) );
            if( !create_ || !destroy_ || !dispatch_ ) {
                release();
                error_ = "AMD FidelityFX runtime exports not found";
                return false;
            }
            return true;
        }

        bool record( const fp3d_upscale::frame &f ) {
            if( !f.command || !f.color || !f.depth || !f.motion || !f.output ||
                !f.render_width || !f.render_height || !f.output_width || !f.output_height ||
                f.render_width > f.output_width || f.render_height > f.output_height ||
                !std::isfinite( f.frame_ms ) || f.frame_ms <= 0.f ||
                !std::isfinite( f.jitter_x ) || !std::isfinite( f.jitter_y ) ||
                !std::isfinite( f.near_plane ) || f.near_plane <= 0.f ||
                !std::isfinite( f.far_plane ) || f.far_plane <= f.near_plane ||
                !std::isfinite( f.vertical_fov ) || f.vertical_fov <= 0.f || f.vertical_fov >= 3.14159f ) {
                error_ = "Invalid FSR 3.1 frame";
                return false;
            }
            if( !available( f.device ) ) {
                return false;
            }

            const auto resources = std::array<SDL_GPUTexture *, 5>{ f.color, f.depth, f.motion,
                                   f.reactive, f.output };
            const auto dimensions = std::array<Uint32, 4>{ f.render_width, f.render_height,
                                    f.output_width, f.output_height };
            dispatch_data data{ *this, f };
            if( !interop( f.device )( f.device, f.command, resources.data(), dimensions.data(),
                                      &evaluate, &data ) ) {
                if( !*error_ ) {
                    error_ = "SDL D3D12 bridge rejected FSR 3.1 frame";
                }
                return false;
            }
            return true;
        }

        void release() {
            destroy_context();
            if( dll_ ) {
                FreeLibrary( dll_ );
                dll_ = nullptr;
            }
            create_ = nullptr;
            destroy_ = nullptr;
            dispatch_ = nullptr;
        }

    private:
        using native_callback = bool ( SDLCALL * )( void *, void *, void *, void *const * );
        using bridge = bool ( SDLCALL * )( SDL_GPUDevice *, SDL_GPUCommandBuffer *,
                                         SDL_GPUTexture *const *, const Uint32 *, native_callback, void * );

        static bridge interop( SDL_GPUDevice *device ) {
            if( !device ) {
                return nullptr;
            }
            const auto props = SDL_GetGPUDeviceProperties( device );
            return props ? reinterpret_cast<bridge>(
                       SDL_GetPointerProperty( props, "cdda.gpu.d3d12.fsr-record.v1", nullptr ) ) : nullptr;
        }
        void destroy_context() {
            if( context_ ) {
                // A resize/release may retire a context that an earlier submitted
                // list is still using. Do not stall the GPU on regular frames.
                SDL_WaitForGPUIdle( device_ );
                destroy_( &context_, nullptr );
                context_ = nullptr;
            }
            device_ = nullptr;
        }

        struct dispatch_data {
            upscaler &self;
            const fp3d_upscale::frame &frame;
        };

        static FfxApiResource texture( void *resource, Uint32 width, Uint32 height, uint32_t format,
                                       uint32_t usage, uint32_t state ) {
            FfxApiResource result{};
            if( resource ) {
                result.resource = resource;
                result.state = state;
                result.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
                result.description.format = format;
                result.description.width = width;
                result.description.height = height;
                result.description.depth = 1;
                result.description.mipCount = 1;
                result.description.usage = usage;
            }
            return result;
        }

        static bool SDLCALL evaluate( void *params, void *native_device, void *command,
                                      void *const *resources ) {
            auto &d = *static_cast<dispatch_data *>( params );
            auto &u = d.self;
            const auto &f = d.frame;
            const auto extents = std::array<Uint32, 4>{ f.render_width, f.render_height,
                                 f.output_width, f.output_height };
            // One SDK context owns the temporal history and is re-created only when
            // its dimensions change. A new context always resets its history.
            const bool create_context = !u.context_ || u.device_ != f.device || u.extents_ != extents;
            if( create_context ) {
                u.destroy_context();
                ffxCreateBackendDX12Desc backend{};
                backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
                backend.device = static_cast<ID3D12Device *>( native_device );
                ffxCreateContextDescUpscale init{};
                init.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
                init.header.pNext = &backend.header;
                init.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
                init.maxRenderSize = { f.render_width, f.render_height };
                init.maxUpscaleSize = { f.output_width, f.output_height };
                if( u.create_( &u.context_, &init.header, nullptr ) != FFX_API_RETURN_OK || !u.context_ ) {
                    u.error_ = "AMD FidelityFX declined FSR 3.1 context creation";
                    return false;
                }
                u.device_ = f.device;
                u.extents_ = extents;
            }

            constexpr auto read = FFX_API_RESOURCE_STATE_COMPUTE_READ;
            constexpr auto ro = FFX_API_RESOURCE_USAGE_READ_ONLY;
            constexpr auto rgba = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
            ffxDispatchDescUpscale call{};
            call.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
            call.commandList = command;
            call.color = texture( resources[0], f.render_width, f.render_height, rgba, ro, read );
            // SDL uses an R32 typeless resource when a D32 texture can be sampled;
            // FidelityFX creates a compatible R32_FLOAT SRV for depth.
            call.depth = texture( resources[1], f.render_width, f.render_height,
                                  FFX_API_SURFACE_FORMAT_R32_FLOAT, FFX_API_RESOURCE_USAGE_DEPTHTARGET, read );
            call.motionVectors = texture( resources[2], f.render_width, f.render_height,
                                          FFX_API_SURFACE_FORMAT_R16G16_FLOAT, ro, read );
            call.reactive = texture( resources[3], f.render_width, f.render_height,
                                     FFX_API_SURFACE_FORMAT_R8_UNORM, ro, read );
            call.output = texture( resources[4], f.output_width, f.output_height, rgba,
                                   FFX_API_RESOURCE_USAGE_UAV, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS );
            call.jitterOffset = { f.jitter_x, f.jitter_y };
            call.motionVectorScale = { 1.0f, 1.0f }; // Already in render pixels, previous minus current.
            call.renderSize = { f.render_width, f.render_height };
            call.upscaleSize = { f.output_width, f.output_height };
            call.frameTimeDelta = f.frame_ms;
            call.preExposure = 1.f;
            call.reset = f.reset || create_context || !u.last_dispatch_ok_;
            call.cameraNear = f.near_plane;
            call.cameraFar = f.far_plane;
            call.cameraFovAngleVertical = f.vertical_fov;
            call.viewSpaceToMetersFactor = 1.f;
            u.last_dispatch_ok_ = u.dispatch_( &u.context_, &call.header ) == FFX_API_RETURN_OK;
            if( !u.last_dispatch_ok_ ) {
                u.error_ = "AMD FidelityFX FSR 3.1 dispatch failed";
            }
            return u.last_dispatch_ok_;
        }

        HMODULE dll_ = nullptr;
        PfnFfxCreateContext create_ = nullptr;
        PfnFfxDestroyContext destroy_ = nullptr;
        PfnFfxDispatch dispatch_ = nullptr;
        ffxContext context_ = nullptr;
        SDL_GPUDevice *device_ = nullptr;
        std::array<Uint32, 4> extents_{};
        bool last_dispatch_ok_ = false;
#else
        bool available( SDL_GPUDevice * ) {
            error_ = "FSR 3.1 SDK headers not included in this build";
            return false;
        }
        bool record( const fp3d_upscale::frame &f ) {
            return available( f.device );
        }
        void release() {}

    private:
#endif
        const char *error_ = "";
};
} // namespace fp3d_fsr3

#endif // CATA_SRC_FP3D_FSR3_UPSCALER_H
