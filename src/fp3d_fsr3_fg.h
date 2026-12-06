#pragma once
#ifndef CATA_SRC_FP3D_FSR3_FG_H
#define CATA_SRC_FP3D_FSR3_FG_H

#include "fp3d_upscale_frame.h"

#include <SDL3/SDL.h>
#include <array>
#include <cstdint>

#if defined(_WIN32) && __has_include(<ffx_api/ffx_framegeneration.h>)
#include <windows.h>
#include <ffx_api/ffx_framegeneration.h>
#include <ffx_api/dx12/ffx_api_dx12.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#endif

namespace fp3d_fsr3_fg
{
struct camera_basis {
    std::array<float, 3> position{};
    std::array<float, 3> up{ 0.f, 1.f, 0.f };
    std::array<float, 3> right{ 1.f, 0.f, 0.f };
    std::array<float, 3> forward{ 0.f, 0.f, -1.f };
};

enum class outcome { failed, primed, generated };

// Synchronous recording into a caller-owned SDL command buffer. No swapchain
// or presentation ownership. GPU output on priming/reset is never presented.
class generator
{
    public:
        generator() = default;
        ~generator() {
            release();
        }
        generator( const generator & ) = delete;
        generator &operator=( const generator & ) = delete;

        const char *last_error() const {
            return error_;
        }
        void invalidate() {
            history_ = false;
        }

#if defined(_WIN32) && __has_include(<ffx_api/ffx_framegeneration.h>)
        bool available( SDL_GPUDevice *device ) {
            if( !interop( device ) ) {
                error_ = "FSR 3.1 frame generation requires the CDDA SDL D3D12 FG bridge";
                return false;
            }
            if( dll_ ) {
                return true;
            }
            const char *base = SDL_GetBasePath();
            if( !base ) {
                error_ = "FSR 3.1 frame generation cannot determine application directory";
                return false;
            }
            const auto path = std::filesystem::u8path( base ) / L"amd_fidelityfx_dx12.dll";
            dll_ = LoadLibraryExW( path.c_str(), nullptr,
                                   LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 );
            if( !dll_ ) {
                error_ = "AMD FidelityFX SDK 1.1.4 runtime is missing";
                return false;
            }
            create_ = reinterpret_cast<PfnFfxCreateContext>( GetProcAddress( dll_, "ffxCreateContext" ) );
            destroy_ = reinterpret_cast<PfnFfxDestroyContext>( GetProcAddress( dll_, "ffxDestroyContext" ) );
            configure_ = reinterpret_cast<PfnFfxConfigure>( GetProcAddress( dll_, "ffxConfigure" ) );
            dispatch_ = reinterpret_cast<PfnFfxDispatch>( GetProcAddress( dll_, "ffxDispatch" ) );
            if( !create_ || !destroy_ || !configure_ || !dispatch_ ) {
                release();
                error_ = "AMD FidelityFX frame generation runtime exports not found";
                return false;
            }
            return true;
        }

        outcome record( const fp3d_upscale::frame &frame, SDL_GPUTexture *display_scene,
                        SDL_GPUTexture *generated_output, const camera_basis &camera ) {
            error_ = "";
            if( !frame.command || !frame.depth || !frame.motion || !display_scene || !generated_output ||
                display_scene == generated_output ||
                !frame.render_width || !frame.render_height || !frame.output_width || !frame.output_height ||
                frame.render_width > frame.output_width || frame.render_height > frame.output_height ||
                !std::isfinite( frame.frame_ms ) || frame.frame_ms <= 0.f ||
                !std::isfinite( frame.jitter_x ) || !std::isfinite( frame.jitter_y ) ||
                !std::isfinite( frame.near_plane ) || frame.near_plane <= 0.f ||
                !std::isfinite( frame.far_plane ) || frame.far_plane <= frame.near_plane ||
                !std::isfinite( frame.vertical_fov ) || frame.vertical_fov <= 0.f ||
                frame.vertical_fov >= 3.14159f ) {
                error_ = "Invalid FSR 3.1 frame generation inputs";
                invalidate();
                return outcome::failed;
            }
            if( !available( frame.device ) ) {
                invalidate();
                return outcome::failed;
            }
            const auto textures = std::array<SDL_GPUTexture *, 5>{ display_scene, frame.depth,
                                  frame.motion, nullptr, generated_output };
            const auto dimensions = std::array<Uint32, 4>{ frame.render_width, frame.render_height,
                                    frame.output_width, frame.output_height };
            dispatch_data data{ *this, frame, camera };
            if( !interop( frame.device )( frame.device, frame.command, textures.data(), dimensions.data(),
                                          &evaluate, &data ) ) {
                if( !*error_ ) {
                    error_ = "SDL D3D12 bridge rejected FSR 3.1 frame generation inputs";
                }
                invalidate();
                return outcome::failed;
            }
            return data.priming ? outcome::primed : outcome::generated;
        }

        void release() {
            destroy_context();
            if( dll_ ) {
                FreeLibrary( dll_ );
                dll_ = nullptr;
            }
            create_ = nullptr;
            destroy_ = nullptr;
            configure_ = nullptr;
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
                       SDL_GetPointerProperty( props, "cdda.gpu.d3d12.fsr-generate.v1", nullptr ) ) : nullptr;
        }

        void destroy_context() {
            if( context_ ) {
                // Only resize/teardown waits, never the normal record path.
                SDL_WaitForGPUIdle( device_ );
                destroy_( &context_, nullptr );
                context_ = nullptr;
            }
            device_ = nullptr;
            frame_id_ = 0;
            invalidate();
        }

        struct dispatch_data {
            generator &owner;
            const fp3d_upscale::frame &frame;
            const camera_basis &camera;
            bool priming = true;
        };

        static FfxApiResource texture( void *resource, Uint32 width, Uint32 height, uint32_t format,
                                       uint32_t usage, uint32_t state ) {
            FfxApiResource result{};
            result.resource = resource;
            result.state = state;
            result.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
            result.description.format = format;
            result.description.width = width;
            result.description.height = height;
            result.description.depth = 1;
            result.description.mipCount = 1;
            result.description.usage = usage;
            return result;
        }

        static bool SDLCALL evaluate( void *parameters, void *native_device, void *command,
                                      void *const *images ) {
            auto &d = *static_cast<dispatch_data *>( parameters );
            auto &g = d.owner;
            const auto &f = d.frame;
            constexpr uint32_t rgba = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
            const auto extents = std::array<Uint32, 4>{ f.render_width, f.render_height,
                                 f.output_width, f.output_height };
            if( !g.context_ || g.device_ != f.device || g.extents_ != extents ) {
                g.destroy_context();
                ffxCreateBackendDX12Desc backend{};
                backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
                backend.device = static_cast<ID3D12Device *>( native_device );
                ffxCreateContextDescFrameGeneration context{};
                context.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
                context.header.pNext = &backend.header;
                context.displaySize = { f.output_width, f.output_height };
                context.maxRenderSize = { f.render_width, f.render_height };
                context.backBufferFormat = rgba;
                if( g.create_( &g.context_, &context.header, nullptr ) != FFX_API_RETURN_OK || !g.context_ ) {
                    g.error_ = "AMD FidelityFX declined FSR 3.1 frame generation context creation";
                    return false;
                }
                g.device_ = f.device;
                g.extents_ = extents;
            }

            const std::uint64_t id = g.frame_id_++;
            ffxConfigureDescFrameGeneration config{};
            config.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
            config.frameID = id;
            config.frameGenerationEnabled = true;
            config.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
            if( g.configure_( &g.context_, &config.header ) != FFX_API_RETURN_OK ) {
                g.error_ = "FSR 3.1 frame generation configuration failed";
                return false;
            }

            constexpr auto read = FFX_API_RESOURCE_STATE_COMPUTE_READ;
            constexpr auto ro = FFX_API_RESOURCE_USAGE_READ_ONLY;
            ffxDispatchDescFrameGenerationPrepareCameraInfo camera{};
            camera.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_CAMERAINFO;
            std::copy( d.camera.position.begin(), d.camera.position.end(), camera.cameraPosition );
            std::copy( d.camera.up.begin(), d.camera.up.end(), camera.cameraUp );
            std::copy( d.camera.right.begin(), d.camera.right.end(), camera.cameraRight );
            std::copy( d.camera.forward.begin(), d.camera.forward.end(), camera.cameraForward );
            ffxDispatchDescFrameGenerationPrepare prepare{};
            prepare.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE;
            prepare.header.pNext = &camera.header;
            prepare.frameID = id;
            prepare.commandList = command;
            prepare.renderSize = { f.render_width, f.render_height };
            prepare.jitterOffset = { f.jitter_x, f.jitter_y };
            prepare.motionVectorScale = { 1.f, 1.f };
            prepare.frameTimeDelta = f.frame_ms;
            prepare.cameraNear = f.near_plane;
            prepare.cameraFar = f.far_plane;
            prepare.cameraFovAngleVertical = f.vertical_fov;
            prepare.viewSpaceToMetersFactor = 1.f;
            prepare.depth = texture( images[1], f.render_width, f.render_height, FFX_API_SURFACE_FORMAT_R32_FLOAT,
                                     FFX_API_RESOURCE_USAGE_DEPTHTARGET, read );
            prepare.motionVectors = texture( images[2], f.render_width, f.render_height,
                                             FFX_API_SURFACE_FORMAT_R16G16_FLOAT, ro, read );
            if( g.dispatch_( &g.context_, &prepare.header ) != FFX_API_RETURN_OK ) {
                g.error_ = "FSR 3.1 frame generation input preparation failed";
                return false;
            }

            d.priming = f.reset || !g.history_;
            ffxDispatchDescFrameGeneration interpolate{};
            interpolate.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
            interpolate.commandList = command;
            interpolate.frameID = id;
            interpolate.presentColor = texture( images[0], f.output_width, f.output_height, rgba, ro, read );
            interpolate.outputs[0] = texture( images[4], f.output_width, f.output_height, rgba,
                                                FFX_API_RESOURCE_USAGE_UAV,
                                                FFX_API_RESOURCE_STATE_UNORDERED_ACCESS );
            interpolate.numGeneratedFrames = 1;
            interpolate.reset = d.priming;
            interpolate.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
            if( g.dispatch_( &g.context_, &interpolate.header ) != FFX_API_RETURN_OK ) {
                g.error_ = "FSR 3.1 optical-flow interpolation dispatch failed";
                return false;
            }
            g.history_ = true;
            return true;
        }

        HMODULE dll_ = nullptr;
        PfnFfxCreateContext create_ = nullptr;
        PfnFfxDestroyContext destroy_ = nullptr;
        PfnFfxConfigure configure_ = nullptr;
        PfnFfxDispatch dispatch_ = nullptr;
        ffxContext context_ = nullptr;
        SDL_GPUDevice *device_ = nullptr;
        std::array<Uint32, 4> extents_{};
        std::uint64_t frame_id_ = 0;
#else
        bool available( SDL_GPUDevice * ) {
            error_ = "FSR 3.1 frame generation SDK headers not included in this build";
            return false;
        }
        outcome record( const fp3d_upscale::frame &f, SDL_GPUTexture *, SDL_GPUTexture *,
                        const camera_basis & ) {
            available( f.device );
            return outcome::failed;
        }
        void release() {
            invalidate();
        }

    private:
#endif
        bool history_ = false;
        const char *error_ = "";
};
} // namespace fp3d_fsr3_fg

#endif // CATA_SRC_FP3D_FSR3_FG_H
