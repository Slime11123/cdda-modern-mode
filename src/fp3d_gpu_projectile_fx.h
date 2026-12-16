#pragma once
#ifndef CATA_SRC_FP3D_GPU_PROJECTILE_FX_H
#define CATA_SRC_FP3D_GPU_PROJECTILE_FX_H

#include "fp3d_draw_probe.h"
#include "fp3d_gpu_target.h"
#include "fp3d_projectile_fx.h"

namespace fp3d_gpu
{
class projectile_pipeline
{
    public:
        projectile_pipeline() = default;
        projectile_pipeline( const projectile_pipeline & ) = delete;
        projectile_pipeline &operator=( const projectile_pipeline & ) = delete;
        ~projectile_pipeline() {
            if( pipeline_ ) {
                SDL_ReleaseGPUGraphicsPipeline( device_, pipeline_ );
            }
            if( sampler_ ) {
                SDL_ReleaseGPUSampler( device_, sampler_ );
            }
        }

        bool initialize( SDL_GPUDevice *device, SDL_GPUShader *vertex, SDL_GPUShader *fragment ) {
            if( !vertex || !fragment ) {
                return false;
            }
            device_ = device;
            SDL_GPUSamplerCreateInfo sampler{};
            sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
            sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w =
                                         SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            sampler_ = SDL_CreateGPUSampler( device_, &sampler );
            if( !sampler_ ) {
                return false;
            }
            SDL_GPUColorTargetDescription color{};
            color.format = scene_target::color_format();
            color.blend_state.enable_blend = true;
            color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            SDL_GPUGraphicsPipelineCreateInfo info{};
            info.vertex_shader = vertex;
            info.fragment_shader = fragment;
            info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            info.target_info.color_target_descriptions = &color;
            info.target_info.num_color_targets = 1;
            pipeline_ = SDL_CreateGPUGraphicsPipeline( device_, &info );
            return pipeline_ != nullptr;
        }

        bool draw( SDL_GPUCommandBuffer *cmd, const scene_target &target,
                   const fp3d_projectile_fx::uniforms &projectiles, Uint32 count ) const {
            SDL_GPUColorTargetInfo color{};
            color.texture = target.native_color();
            color.load_op = SDL_GPU_LOADOP_LOAD;
            color.store_op = SDL_GPU_STOREOP_STORE;
            auto *pass = SDL_BeginGPURenderPass( cmd, &color, 1, nullptr );
            if( !pass ) {
                return false;
            }
            SDL_BindGPUGraphicsPipeline( pass, pipeline_ );
            SDL_PushGPUVertexUniformData( cmd, 0, &projectiles, sizeof( projectiles ) );
            const SDL_GPUTextureSamplerBinding depth{ target.depth(), sampler_ };
            SDL_BindGPUFragmentSamplers( pass, 0, &depth, 1 );
            fp3d_regression::draw_probe::direct();
            SDL_DrawGPUPrimitives( pass, 6, count, 0, 0 );
            SDL_EndGPURenderPass( pass );
            return true;
        }

    private:
        SDL_GPUDevice *device_ = nullptr;
        SDL_GPUGraphicsPipeline *pipeline_ = nullptr;
        SDL_GPUSampler *sampler_ = nullptr;
};
} // namespace fp3d_gpu

#endif
