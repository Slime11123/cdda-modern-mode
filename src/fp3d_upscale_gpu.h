#pragma once
#ifndef CATA_SRC_FP3D_UPSCALE_GPU_H
#define CATA_SRC_FP3D_UPSCALE_GPU_H

#include <cstdint>

#include <SDL3/SDL.h>
#include "fp3d_upscale_frame.h"
#include "fp3d_upscale_motion.h"
#include "fp3d_upscale_motion_bytecode.inc"

namespace fp3d_upscale
{
// RGBA8 storage output that SDL's renderer can sample without copying.
class presentation_storage
{
    public:
        explicit presentation_storage( SDL_Renderer *renderer ) : renderer_( renderer ),
            device_( SDL_GetGPURendererDevice( renderer ) ) {}
        presentation_storage( const presentation_storage & ) = delete;
        presentation_storage &operator=( const presentation_storage & ) = delete;
        ~presentation_storage() { clear(); }

        bool allocate( Uint32 width, Uint32 height ) {
            if( wrapped_ && width_ == width && height_ == height ) {
                return true;
            }
            clear();
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
            info.width = width;
            info.height = height;
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            native_ = SDL_CreateGPUTexture( device_, &info );
            const SDL_PropertiesID props = native_ ? SDL_CreateProperties() : 0;
            if( props ) {
                if( SDL_SetNumberProperty( props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32 ) &&
                    SDL_SetNumberProperty( props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width ) &&
                    SDL_SetNumberProperty( props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height ) &&
                    SDL_SetPointerProperty( props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, native_ ) ) {
                    wrapped_ = SDL_CreateTextureWithProperties( renderer_, props );
                }
                SDL_DestroyProperties( props );
            }
            if( !wrapped_ || !SDL_SetTextureBlendMode( wrapped_, SDL_BLENDMODE_NONE ) ) {
                clear();
                return false;
            }
            width_ = width;
            height_ = height;
            return true;
        }

        void clear() {
            if( wrapped_ ) {
                SDL_DestroyTexture( wrapped_ );
                wrapped_ = nullptr;
            }
            if( native_ ) {
                SDL_ReleaseGPUTexture( device_, native_ );
                native_ = nullptr;
            }
        }

        SDL_Texture *wrapped() const { return wrapped_; }
        SDL_GPUTexture *native() const { return native_; }

    private:
        SDL_Renderer *renderer_;
        SDL_GPUDevice *device_;
        SDL_GPUTexture *native_ = nullptr;
        SDL_Texture *wrapped_ = nullptr;
        Uint32 width_ = 0;
        Uint32 height_ = 0;
};

struct motion_constants {
    matrix4 previous_from_current;
    float jitter_x;
    float jitter_y;
    Uint32 width;
    Uint32 height;
    float previous_jitter_x;
    float previous_jitter_y;
    Uint32 reset;
    Uint32 padding = 0;
};
static_assert( sizeof( motion_constants ) == 96 );

class gpu_inputs
{
    public:
        explicit gpu_inputs( SDL_Renderer *renderer ) : renderer_( renderer ),
            device_( SDL_GetGPURendererDevice( renderer ) ), output_( renderer ) {}
        gpu_inputs( const gpu_inputs & ) = delete;
        gpu_inputs &operator=( const gpu_inputs & ) = delete;
        ~gpu_inputs() {
            clear_images();
            if( pipeline_ ) {
                SDL_ReleaseGPUComputePipeline( device_, pipeline_ );
            }
            if( sampler_ ) {
                SDL_ReleaseGPUSampler( device_, sampler_ );
            }
        }

        bool allocate( Uint32 render_width, Uint32 render_height,
                       Uint32 output_width, Uint32 output_height, bool want_output = true ) {
            if( !device_ || !render_width || !render_height || output_width < render_width ||
                output_height < render_height ) {
                return SDL_SetError( "Invalid upscaler dimensions or renderer" );
            }
            if( !motion_ || !reactive_ || render_width_ != render_width || render_height_ != render_height ) {
                clear_images();
                motion_ = make_texture( SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, render_width, render_height );
                reactive_ = make_texture( SDL_GPU_TEXTUREFORMAT_R8_UNORM, render_width, render_height );
                if( !motion_ || !reactive_ ) {
                    clear_images();
                    return false;
                }
                render_width_ = render_width;
                render_height_ = render_height;
            }
            if( !want_output ) {
                output_.clear();
                return true;
            }
            return output_.allocate( output_width, output_height );
        }

        bool record_static_motion( SDL_GPUCommandBuffer *command, SDL_GPUTexture *depth,
                                    SDL_GPUTexture *color, SDL_GPUTexture *previous_color,
                                    const matrix4 &reprojection, const std::array<float, 2> &jitter,
                                    const std::array<float, 2> &previous_jitter, bool reset ) {
            if( !motion_ || !reactive_ || !command || !depth || !color || !initialize_pipeline() ) {
                return false;
            }
            const SDL_GPUStorageTextureReadWriteBinding outputs[] = {
                { motion_, 0, 0, false, 0, 0, 0 }, { reactive_, 0, 0, false, 0, 0, 0 }
            };
            auto *pass = SDL_BeginGPUComputePass( command, outputs, 2, nullptr, 0 );
            if( !pass ) {
                return false;
            }
            const SDL_GPUTextureSamplerBinding samples[] = {
                { depth, sampler_ }, { color, sampler_ },
                { previous_color && !reset ? previous_color : color, sampler_ }
            };
            const motion_constants constants{ reprojection, jitter[0], jitter[1], render_width_, render_height_,
                                              previous_jitter[0], previous_jitter[1], reset || !previous_color };
            SDL_BindGPUComputePipeline( pass, pipeline_ );
            SDL_BindGPUComputeSamplers( pass, 0, samples, 3 );
            SDL_PushGPUComputeUniformData( command, 0, &constants, sizeof( constants ) );
            SDL_DispatchGPUCompute( pass, ( render_width_ + 7 ) / 8, ( render_height_ + 7 ) / 8, 1 );
            SDL_EndGPUComputePass( pass );
            return true;
        }

        SDL_Texture *presentation() const { return output_.wrapped(); }
        SDL_GPUTexture *output() const { return output_.native(); }
        SDL_GPUTexture *motion() const { return motion_; }
        SDL_GPUTexture *reactive() const { return reactive_; }

    private:
        SDL_GPUTexture *make_texture( SDL_GPUTextureFormat format, Uint32 width, Uint32 height ) {
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = format;
            info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
            info.width = width;
            info.height = height;
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            return SDL_CreateGPUTexture( device_, &info );
        }

        bool initialize_pipeline() {
            if( !( SDL_GetGPUShaderFormats( device_ ) & SDL_GPU_SHADERFORMAT_DXIL ) ) {
                return SDL_SetError( "FP3D upscaler motion requires DXIL" );
            }
            if( !pipeline_ ) {
                SDL_GPUComputePipelineCreateInfo info{};
                info.code = motion_dxil;
                info.code_size = sizeof( motion_dxil );
                info.entrypoint = "main";
                info.format = SDL_GPU_SHADERFORMAT_DXIL;
                info.num_samplers = 3;
                info.num_readwrite_storage_textures = 2;
                info.num_uniform_buffers = 1;
                info.threadcount_x = 8;
                info.threadcount_y = 8;
                info.threadcount_z = 1;
                pipeline_ = SDL_CreateGPUComputePipeline( device_, &info );
            }
            if( !sampler_ ) {
                SDL_GPUSamplerCreateInfo info{};
                info.min_filter = SDL_GPU_FILTER_NEAREST;
                info.mag_filter = SDL_GPU_FILTER_NEAREST;
                info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
                info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
                info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
                info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
                sampler_ = SDL_CreateGPUSampler( device_, &info );
            }
            return pipeline_ && sampler_;
        }

        void clear_images() {
            output_.clear();
            if( reactive_ ) {
                SDL_ReleaseGPUTexture( device_, reactive_ );
                reactive_ = nullptr;
            }
            if( motion_ ) {
                SDL_ReleaseGPUTexture( device_, motion_ );
                motion_ = nullptr;
            }
        }

        SDL_Renderer *renderer_;
        SDL_GPUDevice *device_;
        SDL_GPUComputePipeline *pipeline_ = nullptr;
        SDL_GPUSampler *sampler_ = nullptr;
        SDL_GPUTexture *motion_ = nullptr;
        SDL_GPUTexture *reactive_ = nullptr;
        presentation_storage output_;
        Uint32 render_width_ = 0;
        Uint32 render_height_ = 0;
};
} // namespace fp3d_upscale
#endif // CATA_SRC_FP3D_UPSCALE_GPU_H
