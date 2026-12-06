// Standalone SDL D3D12 compute smoke: dispatch two frames and read back the
// larger output. Link with the adapter and official FSR 2.2.1 host sources.
#include "fp3d_fsr2_sdl.h"
#include "fp3d_upscale_frame.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace
{
void require( bool ok, const char *label )
{
    if( !ok ) {
        std::fprintf( stderr, "%s: %s\n", label, SDL_GetError() );
        std::exit( 1 );
    }
}

SDL_GPUTexture *make_texture( SDL_GPUDevice *device, Uint32 w, Uint32 h,
                              SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage )
{
    SDL_GPUTextureCreateInfo d{};
    d.format = format;
    d.type = SDL_GPU_TEXTURETYPE_2D;
    d.usage = usage;
    d.width = w;
    d.height = h;
    d.num_levels = d.layer_count_or_depth = 1;
    if( !SDL_GPUTextureSupportsFormat( device, d.format, d.type, d.usage ) ) {
        std::fprintf( stderr, "Unsupported fixture texture format %d usage %u\n", format, usage );
        std::exit( 1 );
    }
    auto *texture = SDL_CreateGPUTexture( device, &d );
    require( texture != nullptr, "make texture" );
    return texture;
}

void clear_input( SDL_GPUCommandBuffer *command, SDL_GPUTexture *color, SDL_GPUTexture *motion,
                  SDL_GPUTexture *depth )
{
    SDL_GPUColorTargetInfo targets[2]{};
    targets[0].texture = color;
    targets[0].clear_color = { .8f, .25f, .1f, 1.f };
    targets[1].texture = motion;
    for( auto &target : targets ) {
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPUDepthStencilTargetInfo Z{};
    Z.texture = depth;
    Z.clear_depth = .42f;
    Z.load_op = SDL_GPU_LOADOP_CLEAR;
    Z.store_op = SDL_GPU_STOREOP_STORE;
    auto *pass = SDL_BeginGPURenderPass( command, targets, 2, &Z );
    require( pass != nullptr, "input clear" );
    SDL_EndGPURenderPass( pass );
}
} // namespace

int main()
{
    SDL_SetHint( SDL_HINT_ASSERT, "abort" );
    require( SDL_Init( SDL_INIT_VIDEO ), "SDL init" );
    constexpr Uint32 in_w = 128, in_h = 96, out_w = 192, out_h = 144;
    auto *device = SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL, true, "direct3d12" );
    require( device != nullptr, "D3D12 DXIL device" );
    const auto sampled_color = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    auto *color = make_texture( device, in_w, in_h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                sampled_color );
    auto *motion = make_texture( device, in_w, in_h, SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,
                                 sampled_color );
    auto *depth = make_texture( device, in_w, in_h, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER );
    auto *output = make_texture( device, out_w, out_h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                 SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER );
    SDL_GPUTransferBufferCreateInfo down{};
    down.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    down.size = out_w * out_h * 4;
    auto *readback = SDL_CreateGPUTransferBuffer( device, &down );
    require( readback != nullptr, "download buffer" );
    {
        fp3d_fsr2::context upscaler;
        for( unsigned step = 0; step < 3; ++step ) {
            auto *cmd = SDL_AcquireGPUCommandBuffer( device );
            require( cmd != nullptr, "command buffer" );
            clear_input( cmd, color, motion, depth );
            fp3d_upscale::frame f;
            f.device = device;
            f.command = cmd;
            f.color = color;
            f.motion = motion;
            f.depth = depth;
            f.output = output;
            f.render_width = in_w;
            f.render_height = in_h;
            f.output_width = out_w;
            f.output_height = out_h;
            f.jitter_x = step == 1 ? .25f : 0.f;
            f.jitter_y = step == 1 ? -.167f : 0.f;
            f.reset = step != 1;
            require( upscaler.dispatch( f ), "AMD FSR 2.2.1 dispatch" );
            auto *cp = SDL_BeginGPUCopyPass( cmd );
            SDL_GPUTextureRegion from{};
            from.texture = output;
            from.w = out_w;
            from.h = out_h;
            from.d = 1;
            SDL_GPUTextureTransferInfo to{};
            to.transfer_buffer = readback;
            SDL_DownloadFromGPUTexture( cp, &from, &to );
            SDL_EndGPUCopyPass( cp );
            auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( cmd );
            require( fence != nullptr, "submit FSR2" );
            require( SDL_WaitForGPUFences( device, true, &fence, 1 ), "FSR2 fence" );
            SDL_ReleaseGPUFence( device, fence );
            const auto *data = static_cast<unsigned char *>( SDL_MapGPUTransferBuffer(
                                   device, readback, false ) );
            require( data != nullptr, "read back enlarged color" );
            const unsigned center = ( out_w * out_h / 2 + out_w / 2 ) * 4;
            std::printf( "step %u output %ux%u: center RGB = %u %u %u\n", step, out_w, out_h,
                         data[center], data[center + 1], data[center + 2] );
            require( data[center] > 135 && data[center + 1] > 35 && data[center + 1] < 105 &&
                     data[center + 2] < 80, "FSR2 output color differs materially from input" );
            SDL_UnmapGPUTransferBuffer( device, readback );
        }
    }
    SDL_ReleaseGPUTransferBuffer( device, readback );
    for( auto *texture : { color, motion, depth, output } ) {
        SDL_ReleaseGPUTexture( device, texture );
    }
    SDL_DestroyGPUDevice( device );
    SDL_Quit();
    return 0;
}
