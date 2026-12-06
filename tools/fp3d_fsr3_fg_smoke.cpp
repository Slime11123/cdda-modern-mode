#include "fp3d_fsr3_fg.h"
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>

static void require( bool ok, const char *message )
{
    if( !ok ) {
        std::fprintf( stderr, "%s: %s\n", message, SDL_GetError() );
        std::exit( 2 );
    }
}

int main()
{
    using namespace fp3d_fsr3_fg;
    require( SDL_Init( SDL_INIT_VIDEO ), "SDL init" );
    auto *device = SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_DXBC,
                                       false, "direct3d12" );
    require( device, "create SDL GPU device" );

    generator fg;
    require( fg.available( device ), fg.last_error() );
    constexpr Uint32 rw = 320;
    constexpr Uint32 rh = 180;
    constexpr Uint32 dw = 480;
    constexpr Uint32 dh = 270;
    constexpr int step = 12;
    const auto make_texture = [&]( Uint32 w, Uint32 h, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage ) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = format;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | usage;
        info.width = w;
        info.height = h;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        auto *texture = SDL_CreateGPUTexture( device, &info );
        require( texture, "allocate texture" );
        return texture;
    };
    const auto rgba = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    auto *color = make_texture( dw, dh, rgba, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET );
    auto *depth = make_texture( rw, rh, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET );
    auto *motion = make_texture( rw, rh, SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT,
                                 SDL_GPU_TEXTUREUSAGE_COLOR_TARGET );
    auto *output = make_texture( dw, dh, rgba, SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE );

    SDL_GPUTransferBufferCreateInfo info{};
    // A 256-byte-aligned row pitch works with the D3D12 transfer path.
    constexpr Uint32 stride = ( dw + 63 ) / 64 * 64;
    info.size = stride * dh * 4;
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    auto *upload = SDL_CreateGPUTransferBuffer( device, &info );
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    auto *readback = SDL_CreateGPUTransferBuffer( device, &info );
    require( upload && readback, "allocate QA transfers" );

    const auto value = []( int x, int y ) -> Uint8 {
        // A smooth but nonperiodic scene translated steadily to test midpoint.
        constexpr float k = .0127f;
        const float shade = 125.f + 33.f * std::sin( x * k + .03f * y ) +
                            42.f * std::sin( x * .057f - .015f * y ) +
                            21.f * std::sin( x * .11f + .09f * y );
        return static_cast<Uint8>( shade );
    };
    fp3d_upscale::frame frame{};
    frame.device = device;
    frame.depth = depth;
    frame.motion = motion;
    frame.render_width = rw;
    frame.render_height = rh;
    frame.output_width = dw;
    frame.output_height = dh;
    frame.frame_ms = 16.667f;
    const SDL_GPUTextureTransferInfo src{ upload, 0, stride, dh };
    const SDL_GPUTextureTransferInfo dst{ readback, 0, stride, dh };
    const SDL_GPUTextureRegion color_region{ color, 0, 0, 0, 0, 0, dw, dh, 1 };
    const SDL_GPUTextureRegion output_region{ output, 0, 0, 0, 0, 0, dw, dh, 1 };
    int midpoints = 0;
    for( int i = 0; i < 8; ++i ) {
        frame.reset = i == 0 || i == 4;
        Uint8 *data = static_cast<Uint8 *>( SDL_MapGPUTransferBuffer( device, upload, false ) );
        require( data, "map input" );
        for( Uint32 y = 0; y < dh; ++y ) {
            for( Uint32 x = 0; x < dw; ++x ) {
                const auto p = 4 * ( y * stride + x );
                const Uint8 gray = value( static_cast<int>( x ) - i * step, y );
                data[p] = gray;
                data[p + 1] = gray;
                data[p + 2] = gray;
                data[p + 3] = 255;
            }
        }
        SDL_UnmapGPUTransferBuffer( device, upload );

        frame.command = SDL_AcquireGPUCommandBuffer( device );
        require( frame.command, "acquire command list" );
        auto *cp = SDL_BeginGPUCopyPass( frame.command );
        require( cp, "begin upload" );
        SDL_UploadToGPUTexture( cp, &src, &color_region, false );
        SDL_EndGPUCopyPass( cp );
        SDL_GPUColorTargetInfo mv{};
        mv.texture = motion;
        mv.clear_color = { -static_cast<float>(step) * rw / dw, 0.f, 0.f, 0.f };
        mv.load_op = SDL_GPU_LOADOP_CLEAR;
        mv.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo z{};
        z.texture = depth;
        z.clear_depth = .6f;
        z.load_op = SDL_GPU_LOADOP_CLEAR;
        z.store_op = SDL_GPU_STOREOP_STORE;
        auto *rp = SDL_BeginGPURenderPass( frame.command, &mv, 1, &z );
        require( rp, "prepare velocity and depth" );
        SDL_EndGPURenderPass( rp );
        const auto status = fg.record( frame, color, output, {} );
        require( status == (frame.reset ? outcome::primed : outcome::generated), fg.last_error() );
        cp = SDL_BeginGPUCopyPass( frame.command );
        require( cp, "begin QA output download" );
        SDL_DownloadFromGPUTexture( cp, &output_region, &dst );
        SDL_EndGPUCopyPass( cp );
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( frame.command );
        require( fence && SDL_WaitForGPUFences( device, true, &fence, 1 ), "wait on generated pixels" );
        SDL_ReleaseGPUFence( device, fence );

        if( !frame.reset ) {
            data = static_cast<Uint8 *>( SDL_MapGPUTransferBuffer( device, readback, false ) );
            require( data, "map interpolated texture" );
            std::uint64_t best = std::numeric_limits<std::uint64_t>::max();
            int best_shift = -1;
            for( int shift = 0; shift <= step; ++shift ) {
                std::uint64_t error = 0;
                for( Uint32 y = 48; y < dh - 48; y += 3 ) {
                    for( Uint32 x = 90; x < dw - 90; x += 3 ) {
                        const auto p = 4 * ( y * stride + x );
                        const int want = value( static_cast<int>( x ) - i * step + shift, y );
                        error += std::abs( static_cast<int>( data[p] ) - want );
                    }
                }
                if( error < best ) {
                    best = error;
                    best_shift = shift;
                }
            }
            SDL_UnmapGPUTransferBuffer( device, readback );
            std::printf( "frame %d: best shift from current %d pixels, endpoints 0 and %d\n",
                         i, best_shift, step );
            if( best_shift > 0 && best_shift < step ) {
                ++midpoints;
            }
        }
    }
    require( midpoints >= 2, "output is only previous/current frames, no confirmed interpolation" );
    SDL_ReleaseGPUTransferBuffer( device, readback );
    SDL_ReleaseGPUTransferBuffer( device, upload );
    for( auto *texture : { color, depth, motion, output } ) {
        SDL_ReleaseGPUTexture( device, texture );
    }
    fg.release();
    SDL_DestroyGPUDevice( device );
    SDL_Quit();
}
