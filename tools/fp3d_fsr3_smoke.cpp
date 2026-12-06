#include "fp3d_fsr3_upscaler.h"

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>

static void require( bool condition, const char *what )
{
    if( !condition ) {
        std::fprintf( stderr, "%s: %s\n", what, SDL_GetError() );
        std::exit( 2 );
    }
}

int main( int argc, char ** )
{
    require( SDL_Init( SDL_INIT_VIDEO ), "init SDL video" );
    SDL_SetHint( SDL_HINT_GPU_DRIVER, "direct3d12" );
    auto *window = SDL_CreateWindow( "FSR3 probe", 128, 128, SDL_WINDOW_HIDDEN );
    require( window, "create SDL window" );
    auto *renderer = SDL_CreateRenderer( window, "gpu" );
    require( renderer, "create SDL GPU renderer" );
    auto *device = SDL_GetGPURendererDevice( renderer );
    require( device, "obtain SDL D3D12 GPU device" );
    fp3d_fsr3::upscaler upscale;
    if( argc > 1 ) {
        require( !upscale.available( device ), "stock SDL should fail closed" );
        std::puts( upscale.last_error() );
        SDL_DestroyRenderer( renderer );
        SDL_DestroyWindow( window );
        SDL_Quit();
        return 0;
    }
    if( !upscale.available( device ) ) {
        std::fprintf( stderr, "%s\n", upscale.last_error() );
        return 3;
    }

    auto draw = [&]( Uint32 rw, Uint32 rh, Uint32 ow, Uint32 oh ) {
        auto texture = [&]( Uint32 w, Uint32 h, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage ) {
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = format;
            info.usage = usage | SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.width = w;
            info.height = h;
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            auto *value = SDL_CreateGPUTexture( device, &info );
            require( value, "create texture" );
            return value;
        };
        fp3d_upscale::frame frame{};
        frame.device = device;
        auto *scene = SDL_CreateTexture( renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                         static_cast<int>( rw ), static_cast<int>( rh ) );
        require( scene, "create SDL renderer scene target" );
        frame.color = static_cast<SDL_GPUTexture *>( SDL_GetPointerProperty( SDL_GetTextureProperties( scene ),
                      SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr ) );
        require( frame.color, "resolve wrapped scene target" );
        frame.motion = texture( rw, rh, SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET );
        frame.reactive = texture( rw, rh, SDL_GPU_TEXTUREFORMAT_R8_UNORM,
                                  SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE );
        frame.depth = texture( rw, rh, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET );
        frame.output = texture( ow, oh, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE );
        frame.render_width = rw;
        frame.render_height = rh;
        frame.output_width = ow;
        frame.output_height = oh;
        frame.near_plane = .2f;
        frame.far_plane = 200.f;
        frame.vertical_fov = 1.f;
        frame.frame_ms = 16.f;

        const Uint32 bytes = ow * oh * 4;
        SDL_GPUTransferBufferCreateInfo read_desc{};
        read_desc.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        read_desc.size = bytes;
        auto *transfer = SDL_CreateGPUTransferBuffer( device, &read_desc );
        require( transfer, "allocate QA GPU readback" );
        for( int i = 0; i < 2; ++i ) {
            frame.command = SDL_AcquireGPUCommandBuffer( device );
            require( frame.command, "acquire command buffer" );
            SDL_GPUColorTargetInfo colors[3]{};
            colors[0].texture = frame.color;
            colors[0].clear_color = { .3f, .6f, .1f, 1.f };
            colors[0].load_op = SDL_GPU_LOADOP_CLEAR;
            colors[0].store_op = SDL_GPU_STOREOP_STORE;
            colors[1].texture = frame.motion;
            colors[1].load_op = SDL_GPU_LOADOP_CLEAR;
            colors[1].store_op = SDL_GPU_STOREOP_STORE;
            colors[2].texture = frame.reactive;
            colors[2].load_op = SDL_GPU_LOADOP_CLEAR;
            colors[2].store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPUDepthStencilTargetInfo depth{};
            depth.texture = frame.depth;
            depth.clear_depth = .7f;
            depth.load_op = SDL_GPU_LOADOP_CLEAR;
            depth.store_op = SDL_GPU_STOREOP_STORE;
            auto *pass = SDL_BeginGPURenderPass( frame.command, colors, 3, &depth );
            require( pass, "clear FSR inputs" );
            SDL_EndGPURenderPass( pass );
            if( !upscale.record( frame ) ) {
                std::fprintf( stderr, "%s; %s\n", upscale.last_error(), SDL_GetError() );
                std::exit( 4 );
            }
            auto *copy = SDL_BeginGPUCopyPass( frame.command );
            require( copy, "begin copy after native dispatch" );
            SDL_GPUTextureRegion region{};
            region.texture = frame.output;
            region.w = ow;
            region.h = oh;
            region.d = 1;
            SDL_GPUTextureTransferInfo destination{};
            destination.transfer_buffer = transfer;
            SDL_DownloadFromGPUTexture( copy, &region, &destination );
            SDL_EndGPUCopyPass( copy );
            auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( frame.command );
            require( fence && SDL_WaitForGPUFences( device, true, &fence, 1 ), "wait for QA GPU frame" );
            SDL_ReleaseGPUFence( device, fence );
            const auto *pixels = static_cast<const Uint8 *>( SDL_MapGPUTransferBuffer( device, transfer, false ) );
            require( pixels, "map QA output" );
            const auto *sample = pixels + ( ( oh / 2 ) * ow + ow / 2 ) * 4;
            std::printf( "frame %d: %u x %u => %u x %u, RGBA %u %u %u %u\n", i,
                         rw, rh, ow, oh, sample[0], sample[1], sample[2], sample[3] );
            require( sample[1] > sample[0] && sample[0] > sample[2] && sample[0] > 20,
                     "expected nonempty upscaled color" );
            SDL_UnmapGPUTransferBuffer( device, transfer );
        }
        SDL_DestroyTexture( scene );
        SDL_ReleaseGPUTransferBuffer( device, transfer );
        for( auto *tex : { frame.depth, frame.motion, frame.reactive, frame.output } ) {
            SDL_ReleaseGPUTexture( device, tex );
        }
    };
    draw( 320, 180, 480, 270 );
    draw( 384, 216, 576, 324 );
    upscale.release();
    SDL_DestroyRenderer( renderer );
    SDL_DestroyWindow( window );
    SDL_Quit();
}
