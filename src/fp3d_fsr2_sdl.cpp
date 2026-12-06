#include "fp3d_fsr2_sdl.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#ifdef CDDA_FSR2_SDL_ENABLED
#include "fp3d_upscale_frame.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <span>
#include <string_view>
#include <vector>

#include <ffx_fsr2.h>
#endif

namespace fp3d_fsr2
{
#ifdef CDDA_FSR2_SDL_ENABLED
namespace
{
#include "fp3d_fsr2_dxil.inc"

struct shader {
    std::span<const unsigned char> code;
    std::span<const wchar_t *const> srv, uav, samplers, uniforms;
    std::array<Uint32, 3> threads;
};
#define FSR2_PASS( i ) { pass_##i, pass_##i##_t, pass_##i##_u, pass_##i##_s, pass_##i##_b, pass_##i##_threads }
const std::array<shader, FFX_FSR2_PASS_COUNT> shaders{ {
        FSR2_PASS( 0 ), FSR2_PASS( 1 ), FSR2_PASS( 2 ), FSR2_PASS( 3 ), FSR2_PASS( 4 ),
        FSR2_PASS( 5 ), FSR2_PASS( 6 ), FSR2_PASS( 7 ), FSR2_PASS( 8 ),
    } };
#undef FSR2_PASS

struct format_info {
    SDL_GPUTextureFormat format;
    unsigned channels;
    bool integer = false;
};

format_info convert_format( FfxSurfaceFormat format )
{
    switch( format ) {
        case FFX_SURFACE_FORMAT_R32G32B32A32_FLOAT:
            return { SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, 4 };
        case FFX_SURFACE_FORMAT_R16G16B16A16_FLOAT:
            return { SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, 4 };
        case FFX_SURFACE_FORMAT_R16G16B16A16_UNORM:
            return { SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM, 4 };
        case FFX_SURFACE_FORMAT_R32G32_FLOAT:
            return { SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT, 2 };
        case FFX_SURFACE_FORMAT_R32_UINT:
            return { SDL_GPU_TEXTUREFORMAT_R32_UINT, 1, true };
        case FFX_SURFACE_FORMAT_R8G8B8A8_UNORM:
            return { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 4 };
        case FFX_SURFACE_FORMAT_R11G11B10_FLOAT:
            return { SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, 4 };
        case FFX_SURFACE_FORMAT_R16G16_FLOAT:
            return { SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, 2 };
        case FFX_SURFACE_FORMAT_R16_FLOAT:
            return { SDL_GPU_TEXTUREFORMAT_R16_FLOAT, 1 };
        case FFX_SURFACE_FORMAT_R16_SNORM:
            return { SDL_GPU_TEXTUREFORMAT_R16_SNORM, 1 };
        case FFX_SURFACE_FORMAT_R8_UNORM:
            return { SDL_GPU_TEXTUREFORMAT_R8_UNORM, 1 };
        case FFX_SURFACE_FORMAT_R8G8_UNORM:
            return { SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, 2 };
        case FFX_SURFACE_FORMAT_R32_FLOAT:
            return { SDL_GPU_TEXTUREFORMAT_R32_FLOAT, 1 };
        default:
            return { SDL_GPU_TEXTUREFORMAT_INVALID, 0 };
    }
}

struct texture {
    SDL_GPUTexture *handle = nullptr;
    FfxResourceDescription desc{};
    bool owned = false;
    std::vector<unsigned char> initial;
};

FfxErrorCode sdl_error( const char *message )
{
    SDL_SetError( "%s", message );
    return FFX_ERROR_BACKEND_API_ERROR;
}

FfxResource external( SDL_GPUTexture *handle, FfxSurfaceFormat format, Uint32 w, Uint32 h,
                      bool depth = false )
{
    FfxResource ret{};
    ret.resource = handle;
    ret.description = { FFX_RESOURCE_TYPE_TEXTURE2D, format, w, h, 1, 1, FFX_RESOURCE_FLAGS_NONE };
    ret.state = FFX_RESOURCE_STATE_COMPUTE_READ;
    ret.isDepth = depth;
    return ret;
}
} // namespace

struct context::state {
    SDL_GPUDevice *device;
    FfxFsr2Context fx{};
    bool ready = false;
    bool recording_ok = true;
    Uint32 render_w, render_h, output_w, output_h;
    SDL_GPUSampler *linear = nullptr;
    SDL_GPUSampler *point = nullptr;
    std::array<SDL_GPUComputePipeline *, 4> clear_pipelines{};
    std::vector<texture> resources{ 1 }; // index 0 is the SDK's null resource
    std::vector<FfxGpuJobDescription> jobs;
    size_t internal_count = 1;

    state( const fp3d_upscale::frame &f ) : device( f.device ), render_w( f.render_width ),
        render_h( f.render_height ), output_w( f.output_width ), output_h( f.output_height ) {}

    ~state() {
        if( ready ) {
            ffxFsr2ContextDestroy( &fx );
        }
        for( auto &r : resources ) {
            if( r.handle && r.owned ) {
                SDL_ReleaseGPUTexture( device, r.handle );
            }
        }
        for( auto *pipeline : owned_pipelines ) {
            if( pipeline ) {
                SDL_ReleaseGPUComputePipeline( device, pipeline );
            }
        }
        for( auto *c : clear_pipelines ) {
            if( c ) {
                SDL_ReleaseGPUComputePipeline( device, c );
            }
        }
        if( linear ) {
            SDL_ReleaseGPUSampler( device, linear );
        }
        if( point ) {
            SDL_ReleaseGPUSampler( device, point );
        }
    }

    static state &self( FfxFsr2Interface *i ) {
        return *static_cast<state *>( i->scratchBuffer );
    }

    texture *get( FfxResourceInternal r ) {
        return r.internalIndex > 0 && static_cast<size_t>( r.internalIndex ) < resources.size() ?
               &resources[r.internalIndex] : nullptr;
    }

    bool init() {
        SDL_GPUSamplerCreateInfo sampler{};
        sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
        sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w =
                                     SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        sampler.max_lod = 32;
        linear = SDL_CreateGPUSampler( device, &sampler );
        sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
        point = SDL_CreateGPUSampler( device, &sampler );
        if( !linear || !point ) {
            return false;
        }

        FfxFsr2ContextDescription d{};
        d.device = device;
        d.maxRenderSize = { render_w, render_h };
        d.displaySize = { output_w, output_h };
        d.flags = FFX_FSR2_ENABLE_AUTO_EXPOSURE;
        auto &cb = d.callbacks;
        cb.scratchBuffer = this;
        cb.scratchBufferSize = sizeof( *this );
        cb.fpCreateBackendContext = []( FfxFsr2Interface *, FfxDevice ) { return FFX_OK; };
        cb.fpDestroyBackendContext = []( FfxFsr2Interface * ) { return FFX_OK; };
        cb.fpGetDeviceCapabilities = []( FfxFsr2Interface *, FfxDeviceCapabilities *caps, FfxDevice ) {
            *caps = {};
            caps->minimumSupportedShaderModel = FFX_SHADER_MODEL_6_2;
            caps->waveLaneCountMin = 32;
            caps->waveLaneCountMax = 64;
            return FFX_OK;
        };
        cb.fpCreateResource = create_resource;
        cb.fpDestroyResource = []( FfxFsr2Interface *i, FfxResourceInternal resource ) {
            auto &s = self( i );
            if( auto *r = s.get( resource ); r && r->handle && r->owned ) {
                SDL_ReleaseGPUTexture( s.device, r->handle );
                *r = {};
            }
            return FFX_OK;
        };
        cb.fpRegisterResource = []( FfxFsr2Interface *i, const FfxResource *in,
        FfxResourceInternal *out ) {
            auto &s = self( i );
            *out = {};
            if( in && in->resource ) {
                out->internalIndex = static_cast<int32_t>( s.resources.size() );
                s.resources.push_back( { static_cast<SDL_GPUTexture *>( in->resource ), in->description,
                                         false, {} } );
            }
            return FFX_OK;
        };
        cb.fpUnregisterResources = []( FfxFsr2Interface *i ) {
            auto &s = self( i );
            s.resources.resize( s.internal_count );
            return FFX_OK;
        };
        cb.fpGetResourceDescription = []( FfxFsr2Interface *i, FfxResourceInternal resource ) {
            auto *r = self( i ).get( resource );
            return r ? r->desc : FfxResourceDescription{};
        };
        cb.fpCreatePipeline = create_pipeline;
        cb.fpDestroyPipeline = []( FfxFsr2Interface *i, FfxPipelineState *p ) {
            if( p->pipeline ) {
                auto &s = self( i );
                auto *gpu = static_cast<SDL_GPUComputePipeline *>( p->pipeline );
                SDL_ReleaseGPUComputePipeline( s.device, gpu );
                for( auto &pipeline : s.owned_pipelines ) {
                    if( pipeline == gpu ) {
                        pipeline = nullptr;
                    }
                }
                p->pipeline = nullptr;
            }
            return FFX_OK;
        };
        cb.fpScheduleGpuJob = []( FfxFsr2Interface *i, const FfxGpuJobDescription *job ) {
            self( i ).jobs.push_back( *job );
            return FFX_OK;
        };
        cb.fpExecuteGpuJobs = []( FfxFsr2Interface *i, FfxCommandList command ) {
            auto &s = self( i );
            s.recording_ok = s.execute( static_cast<SDL_GPUCommandBuffer *>( command ) );
            return s.recording_ok ? FFX_OK : FFX_ERROR_BACKEND_API_ERROR;
        };
        ready = ffxFsr2ContextCreate( &fx, &d ) == FFX_OK;
        internal_count = resources.size();
        return ready;
    }

    std::array<SDL_GPUComputePipeline *, FFX_FSR2_PASS_COUNT> owned_pipelines{};

    static FfxErrorCode create_resource( FfxFsr2Interface *f, const FfxCreateResourceDescription *d,
                                        FfxResourceInternal *out ) {
        auto &s = self( f );
        auto desc = d->resourceDescription;
        const auto format = convert_format( desc.format ).format;
        if( format == SDL_GPU_TEXTUREFORMAT_INVALID || desc.type != FFX_RESOURCE_TYPE_TEXTURE2D ||
            !desc.width || !desc.height ) {
            return sdl_error( "FSR 2 requested an unsupported SDL texture" );
        }
        const bool writable = ( d->usage & FFX_RESOURCE_USAGE_UAV ) != 0;
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = format;
        info.usage = ( format == SDL_GPU_TEXTUREFORMAT_R32_UINT ?
                         SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ : SDL_GPU_TEXTUREUSAGE_SAMPLER ) |
                     ( writable ? SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_SIMULTANEOUS_READ_WRITE : 0 );
        info.width = desc.width;
        info.height = desc.height;
        info.layer_count_or_depth = 1;
        info.num_levels = desc.mipCount ? desc.mipCount :
                          std::bit_width( std::max( desc.width, desc.height ) );
        if( !SDL_GPUTextureSupportsFormat( s.device, info.format, info.type, info.usage ) ) {
            SDL_SetError( "FSR 2 SDL texture unsupported: %ls (format %d, usage %u)", d->name,
                          static_cast<int>( info.format ), info.usage );
            return FFX_ERROR_BACKEND_API_ERROR;
        }
        auto *handle = SDL_CreateGPUTexture( s.device, &info );
        if( !handle ) {
            return FFX_ERROR_BACKEND_API_ERROR;
        }
        desc.mipCount = info.num_levels;
        texture r{ handle, desc, true, {} };
        if( d->initData && d->initDataSize ) {
            const auto *data = static_cast<const unsigned char *>( d->initData );
            r.initial.assign( data, data + d->initDataSize );
        }
        out->internalIndex = static_cast<int32_t>( s.resources.size() );
        s.resources.push_back( std::move( r ) );
        return FFX_OK;
    }

    static FfxErrorCode create_pipeline( FfxFsr2Interface *f, FfxFsr2Pass which,
                                        const FfxPipelineDescription *, FfxPipelineState *out ) {
        const auto index = static_cast<unsigned>( which );
        if( index >= shaders.size() ) {
            return sdl_error( "Invalid FSR 2 pass" );
        }
        const auto &reflect = shaders[index];
        SDL_GPUComputePipelineCreateInfo info{};
        info.code = reflect.code.data();
        info.code_size = reflect.code.size();
        info.entrypoint = "CS";
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        info.num_readonly_storage_textures = static_cast<Uint32>( !reflect.srv.empty() &&
                                             std::wstring_view( reflect.srv.back() ) == L"r_reconstructed_previous_nearest_depth" );
        info.num_samplers = static_cast<Uint32>( reflect.srv.size() ) - info.num_readonly_storage_textures;
        info.num_readwrite_storage_textures = static_cast<Uint32>( reflect.uav.size() );
        info.num_uniform_buffers = static_cast<Uint32>( reflect.uniforms.size() );
        info.threadcount_x = reflect.threads[0];
        info.threadcount_y = reflect.threads[1];
        info.threadcount_z = reflect.threads[2];
        auto &s = self( f );
        auto *gpu = SDL_CreateGPUComputePipeline( s.device, &info );
        if( !gpu ) {
            return FFX_ERROR_BACKEND_API_ERROR;
        }
        s.owned_pipelines[index] = gpu;
        *out = {};
        out->pipeline = gpu;
        // The rootSignature field is unused by the FSR algorithm; retain the
        // shader reflection needed to restore the sampler types per pass.
        out->rootSignature = const_cast<shader *>( &reflect );
        const auto copy = []( const auto &names, FfxResourceBinding *dst ) {
            for( size_t i = 0; i < names.size(); ++i ) {
                dst[i].slotIndex = static_cast<Uint32>( i );
                std::wcsncpy( dst[i].name, names[i], 63 );
            }
            return static_cast<Uint32>( names.size() );
        };
        out->srvCount = copy( reflect.srv, out->srvResourceBindings );
        out->uavCount = copy( reflect.uav, out->uavResourceBindings );
        out->constCount = copy( reflect.uniforms, out->cbResourceBindings );
        return FFX_OK;
    }

    bool upload( SDL_GPUCommandBuffer *cmd, texture &r ) {
        SDL_GPUTransferBufferCreateInfo info{};
        info.size = static_cast<Uint32>( r.initial.size() );
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        auto *buffer = SDL_CreateGPUTransferBuffer( device, &info );
        if( !buffer ) {
            return false;
        }
        auto *memory = SDL_MapGPUTransferBuffer( device, buffer, false );
        if( !memory ) {
            SDL_ReleaseGPUTransferBuffer( device, buffer );
            return false;
        }
        std::memcpy( memory, r.initial.data(), r.initial.size() );
        SDL_UnmapGPUTransferBuffer( device, buffer );
        auto *pass = SDL_BeginGPUCopyPass( cmd );
        SDL_GPUTextureTransferInfo from{};
        from.transfer_buffer = buffer;
        SDL_GPUTextureRegion to{};
        to.texture = r.handle;
        to.w = r.desc.width;
        to.h = r.desc.height;
        to.d = 1;
        SDL_UploadToGPUTexture( pass, &from, &to, false );
        SDL_EndGPUCopyPass( pass );
        SDL_ReleaseGPUTransferBuffer( device, buffer );
        return true;
    }

    bool clear( SDL_GPUCommandBuffer *cmd, const FfxClearFloatJobDescription &job ) {
        const auto *resource = get( job.target );
        if( !resource || !resource->handle ) {
            return SDL_SetError( "Missing FSR 2 clear target" );
        }
        const auto f = convert_format( resource->desc.format );
        const unsigned ix = f.integer ? 3 : f.channels == 4 ? 0 : f.channels == 2 ? 1 : 2;
        const std::array<std::span<const unsigned char>, 4> bytes{
            clear_float4, clear_float2, clear_float1, clear_uint1
        };
        auto *&pipeline = clear_pipelines[ix];
        if( !pipeline ) {
            SDL_GPUComputePipelineCreateInfo info{};
            info.code = bytes[ix].data();
            info.code_size = bytes[ix].size();
            info.entrypoint = "CS";
            info.format = SDL_GPU_SHADERFORMAT_DXIL;
            info.num_readwrite_storage_textures = 1;
            info.num_uniform_buffers = 1;
            info.threadcount_x = 8;
            info.threadcount_y = 8;
            info.threadcount_z = 1;
            pipeline = SDL_CreateGPUComputePipeline( device, &info );
            if( !pipeline ) {
                return false;
            }
        }
        for( Uint32 level = 0; level < resource->desc.mipCount; ++level ) {
            SDL_GPUStorageTextureReadWriteBinding binding{};
            binding.texture = resource->handle;
            binding.mip_level = level;
            auto *pass = SDL_BeginGPUComputePass( cmd, &binding, 1, nullptr, 0 );
            if( !pass ) {
                return false;
            }
            SDL_BindGPUComputePipeline( pass, pipeline );
            if( f.integer ) {
                std::array<Uint32, 4> value{};
                std::transform( std::begin( job.color ), std::end( job.color ), value.begin(),
                []( float v ) { return static_cast<Uint32>( v ); } );
                SDL_PushGPUComputeUniformData( cmd, 0, value.data(), sizeof( value ) );
            } else {
                SDL_PushGPUComputeUniformData( cmd, 0, job.color, sizeof( job.color ) );
            }
            const Uint32 w = std::max( 1u, resource->desc.width >> level );
            const Uint32 h = std::max( 1u, resource->desc.height >> level );
            SDL_DispatchGPUCompute( pass, ( w + 7 ) / 8, ( h + 7 ) / 8, 1 );
            SDL_EndGPUComputePass( pass );
        }
        return true;
    }

    bool compute( SDL_GPUCommandBuffer *cmd, const FfxComputeJobDescription &job ) {
        const auto *reflect = static_cast<const shader *>( job.pipeline.rootSignature );
        std::array<SDL_GPUStorageTextureReadWriteBinding, FFX_MAX_NUM_UAVS> uavs{};
        std::array<SDL_GPUTextureSamplerBinding, FFX_MAX_NUM_SRVS> srvs{};
        for( unsigned n = 0; n < job.pipeline.uavCount; ++n ) {
            const auto *r = get( job.uavs[n] );
            if( !r || !r->handle ) {
                return SDL_SetError( "Missing FSR 2 UAV texture: %ls", job.uavNames[n] );
            }
            uavs[n].texture = r->handle;
            uavs[n].mip_level = std::min( job.uavMip[n], r->desc.mipCount - 1 );
        }
        for( unsigned n = 0; n < job.pipeline.srvCount; ++n ) {
            const auto *r = get( job.srvs[n] );
            if( !r || !r->handle ) {
                return SDL_SetError( "Missing FSR 2 SRV texture: %ls", job.srvNames[n] );
            }
            srvs[n].texture = r->handle;
            srvs[n].sampler = n < reflect->samplers.size() &&
                              std::wstring_view( reflect->samplers[n] ) == L"s_LinearClamp" ? linear : point;
        }
        auto *pass = SDL_BeginGPUComputePass( cmd, uavs.data(), job.pipeline.uavCount, nullptr, 0 );
        if( !pass ) {
            return false;
        }
        SDL_BindGPUComputePipeline( pass, static_cast<SDL_GPUComputePipeline *>( job.pipeline.pipeline ) );
        const bool has_storage = !reflect->srv.empty() &&
                                 std::wstring_view( reflect->srv.back() ) == L"r_reconstructed_previous_nearest_depth";
        const Uint32 sampled_count = job.pipeline.srvCount - has_storage;
        if( sampled_count ) {
            SDL_BindGPUComputeSamplers( pass, 0, srvs.data(), sampled_count );
        }
        if( has_storage ) {
            SDL_GPUTexture *load_only = srvs[sampled_count].texture;
            SDL_BindGPUComputeStorageTextures( pass, 0, &load_only, 1 );
        }
        for( unsigned i = 0; i < job.pipeline.constCount; ++i ) {
            const auto &cb = job.cbs[i];
            SDL_PushGPUComputeUniformData( cmd, i, cb.data, cb.uint32Size * sizeof( Uint32 ) );
        }
        SDL_DispatchGPUCompute( pass, job.dimensions[0], job.dimensions[1], job.dimensions[2] );
        SDL_EndGPUComputePass( pass );
        return true;
    }

    bool execute( SDL_GPUCommandBuffer *cmd ) {
        const auto pending = std::move( jobs );
        jobs.clear();
        for( auto &r : resources ) {
            if( !r.initial.empty() ) {
                if( !upload( cmd, r ) ) {
                    return false;
                }
                r.initial.clear();
            }
        }
        for( const auto &job : pending ) {
            switch( job.jobType ) {
                case FFX_GPU_JOB_CLEAR_FLOAT:
                    if( !clear( cmd, job.clearJobDescriptor ) ) {
                        return false;
                    }
                    break;
                case FFX_GPU_JOB_COMPUTE:
                    if( !compute( cmd, job.computeJobDescriptor ) ) {
                        return false;
                    }
                    break;
                default:
                    return SDL_SetError( "Unsupported FSR 2 GPU job" );
            }
        }
        return true;
    }
};

bool compiled()
{
    return true;
}

bool supported( SDL_GPUDevice *device )
{
    return device && ( SDL_GetGPUShaderFormats( device ) & SDL_GPU_SHADERFORMAT_DXIL );
}

#else
struct context::state {};

bool compiled()
{
    return false;
}

bool supported( SDL_GPUDevice * )
{
    return false;
}
#endif

context::context() = default;
context::~context() = default;

void context::reset()
{
    state_.reset();
}

bool context::dispatch( const fp3d_upscale::frame &f )
{
#ifdef CDDA_FSR2_SDL_ENABLED
    if( !supported( f.device ) || !f.command || !f.color || !f.depth || !f.motion || !f.output ||
        f.render_width < 64 || f.render_height < 64 || f.output_width < f.render_width ||
        f.output_height < f.render_height || f.color == f.output || !std::isfinite( f.vertical_fov ) ||
        f.vertical_fov <= 0 || !std::isfinite( f.frame_ms ) || f.frame_ms <= 0 ||
        !std::isfinite( f.near_plane ) || !std::isfinite( f.far_plane ) ||
        f.near_plane <= 0 || f.far_plane <= f.near_plane ) {
        return SDL_SetError( "Unsupported or incomplete FSR 2 frame" );
    }

    if( !state_ || state_->device != f.device || state_->render_w != f.render_width ||
        state_->render_h != f.render_height || state_->output_w != f.output_width ||
        state_->output_h != f.output_height ) {
        reset();
        state_ = std::make_unique<state>( f );
        if( !state_->init() ) {
            reset();
            return false;
        }
    }

    FfxFsr2DispatchDescription d{};
    d.commandList = f.command;
    d.color = external( f.color, FFX_SURFACE_FORMAT_R8G8B8A8_UNORM, f.render_width, f.render_height );
    d.depth = external( f.depth, FFX_SURFACE_FORMAT_R32_FLOAT, f.render_width, f.render_height, true );
    d.motionVectors = external( f.motion, FFX_SURFACE_FORMAT_R16G16_FLOAT, f.render_width, f.render_height );
    d.reactive = external( f.reactive, FFX_SURFACE_FORMAT_R8_UNORM, f.render_width, f.render_height );
    d.output = external( f.output, FFX_SURFACE_FORMAT_R8G8B8A8_UNORM, f.output_width, f.output_height );
    d.output.state = FFX_RESOURCE_STATE_UNORDERED_ACCESS;
    d.renderSize = { f.render_width, f.render_height };
    d.jitterOffset = { f.jitter_x, f.jitter_y };
    d.motionVectorScale = { 1.f, 1.f }; // Input velocity is already in render pixels.
    d.frameTimeDelta = f.frame_ms;
    d.preExposure = 1;
    d.reset = f.reset;
    d.cameraNear = f.near_plane;
    d.cameraFar = f.far_plane;
    d.cameraFovAngleVertical = f.vertical_fov;
    d.viewSpaceToMetersFactor = 1;
    state_->recording_ok = true;
    const auto result = ffxFsr2ContextDispatch( &state_->fx, &d );
    if( result != FFX_OK || !state_->recording_ok ) {
        if( result != FFX_OK && state_->recording_ok ) {
            SDL_SetError( "FSR 2 dispatch failed: %d", static_cast<int>( result ) );
        }
        reset();
        return false;
    }
    return true;
#else
    ( void )f;
    return SDL_SetError( "FSR 2 SDL backend was not built" );
#endif
}

} // namespace fp3d_fsr2
