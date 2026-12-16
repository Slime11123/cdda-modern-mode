#pragma once
#ifndef CATA_SRC_FP3D_IRIS_GPU_LIGHT_H
#define CATA_SRC_FP3D_IRIS_GPU_LIGHT_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
#include "fp3d_iris_block_light.h"
#include "fp3d_iris_light_compute.inc"

#include "fp3d_gpu_buffer.h"

namespace fp3d_iris
{
// Retain the volume through commit_delta(), and the upload buffer until the
// submitted frame retires. A native frame does not allocate this buffer.
inline bool stage_light_volume( SDL_GPUDevice *device, fp3d_gpu::upload_buffer &buffer,
                                const std::vector<std::uint32_t> &volume )
{
    constexpr Uint32 limit = 16 * 1024 * 1024;
    if( volume.empty() || volume.size() > limit / sizeof( std::uint32_t ) ) {
        return SDL_SetError( "Invalid Iris light volume size" );
    }
    const auto bytes = static_cast<Uint32>( volume.size() * sizeof( std::uint32_t ) );
    return buffer.reserve( device, bytes,
                           SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
                           limit ) && buffer.stage_delta( volume.data(), bytes );
}

struct light_volume_snapshot {
    light_volume_bounds bounds;
    std::shared_ptr<const std::vector<std::uint32_t>> words;
};

inline std::optional<light_volume_snapshot> capture_light_volume(
    const tripoint_abs_ms &origin, const block_light_levels &block, const block_light_levels &sky )
{
    std::array<int, 3> low{ origin.x(), origin.y(), origin.z() }, high = low;
    const auto include = [&]( const block_light_levels &levels ) {
        for( const auto &[p, level] : levels ) {
            const std::array<int, 3> v{ p.x(), p.y(), p.z() };
            for( size_t i = 0; i < 3; ++i ) {
                low[i] = std::min( low[i], v[i] );
                high[i] = std::max( high[i], v[i] );
            }
        }
    };
    include( block );
    include( sky );
    light_volume_bounds bounds{ tripoint_abs_ms( low[0], low[1], low[2] ), {} };
    for( size_t i = 0; i < 3; ++i ) {
        const auto size = std::int64_t( high[i] ) - low[i] + 1;
        if( size > 4 * 1024 * 1024 ) {
            return std::nullopt;
        }
        bounds.extent[i] = static_cast<Uint32>( size );
    }
    auto packed = pack_light_volume( bounds, block, sky );
    if( !packed ) {
        return std::nullopt;
    }
    return light_volume_snapshot{ bounds, std::make_shared<const std::vector<Uint32>>( std::move( *packed ) ) };
}

// One work group per active range of at most 64 instances. Output is a
// vertex buffer directly consumed by Iris; no CPU readback or intermediate copy.
struct light_job {
    Uint32 first, count, mode, tint;
};
// The shader reads only first + thread.x, mode and tint. Contiguous
// ranges with the same receiver rules can share one 64-thread group
// regardless of material. Leave holes and overlapping writes untouched.
inline bool compact_light_jobs( std::vector<light_job> &jobs, Uint32 output_count )
{
    if( jobs.empty() || jobs.size() > output_count ) {
        return false;
    }
    const auto by_index = []( const light_job &a, const light_job &b ) {
        return a.first < b.first;
    };
    if( !std::is_sorted( jobs.begin(), jobs.end(), by_index ) ) {
        std::sort( jobs.begin(), jobs.end(), by_index );
    }
    size_t used = 0;
    for( auto job : jobs ) {
        if( !job.count || job.count > 64 || job.first >= output_count ||
            job.count > output_count - job.first ) {
            return false;
        }
        if( used ) {
            auto &last = jobs[used - 1];
            const Uint32 end = last.first + last.count;
            if( job.first < end ) {
                // The ordered CPU path can handle overlapping writes.
                return false;
            }
            if( end == job.first && last.mode == job.mode && last.tint == job.tint ) {
                const auto fill = std::min( 64u - last.count, job.count );
                last.count += fill;
                job.first += fill;
                job.count -= fill;
            }
        }
        if( job.count ) {
            jobs[used++] = job;
        }
    }
    jobs.resize( used );
    return used <= 65535;
}

struct light_compute_uniforms {
    std::array<std::int32_t, 4> origin_delta;
    std::array<Uint32, 4> extent;
    std::array<float, 4> anchor_floor;
};
static_assert( sizeof( light_job ) == 16 && sizeof( light_compute_uniforms ) == 48 );

class resident_light_compute
{
    public:
        ~resident_light_compute() {
            if( output_ ) {
                SDL_ReleaseGPUBuffer( device_, output_ );
            }
            if( pipeline_ ) {
                SDL_ReleaseGPUComputePipeline( device_, pipeline_ );
            }
        }
        bool stage( SDL_GPUDevice *device, const light_volume_snapshot &volume,
                    std::vector<light_job> jobs, Uint32 output_count,
                    const light_compute_uniforms &uniforms ) {
            if( disabled_ || !volume.words || volume.words->empty() ||
                output_count > 32 * 1024 * 1024 / sizeof( Uint64 ) ||
                !compact_light_jobs( jobs, output_count ) ) {
                return false;
            }
            device_ = device;
            if( !pipeline_ ) {
                SDL_GPUComputePipelineCreateInfo info{};
                info.code = light_compute_shader;
                info.code_size = sizeof( light_compute_shader );
                info.entrypoint = "main";
                info.format = SDL_GPU_SHADERFORMAT_DXIL;
                info.num_readonly_storage_buffers = 3;
                info.num_readwrite_storage_buffers = 1;
                info.num_uniform_buffers = 1;
                info.threadcount_x = 64;
                info.threadcount_y = info.threadcount_z = 1;
                pipeline_ = SDL_CreateGPUComputePipeline( device, &info );
                if( !pipeline_ ) {
                    disabled_ = true;
                    return false;
                }
            }
            const Uint32 bytes = output_count * sizeof( Uint64 );
            if( capacity_ < bytes ) {
                SDL_GPUBufferCreateInfo info{};
                info.usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
                info.size = std::max( bytes, capacity_ * 2 );
                auto *replacement = SDL_CreateGPUBuffer( device, &info );
                if( !replacement ) {
                    return false;
                }
                if( output_ ) {
                    SDL_ReleaseGPUBuffer( device, output_ );
                }
                output_ = replacement;
                capacity_ = info.size;
                invalidate_output();
            }
            volume_ = volume.words;
            jobs_ = std::move( jobs );
            uniforms_ = uniforms;
            const Uint32 volume_bytes = volume_->size() * sizeof( Uint32 );
            const Uint32 job_bytes = jobs_.size() * sizeof( light_job );
            // The light generation owns an immutable volume. Reuse its aligned
            // prefix on subsequent camera-only frames instead of rescanning it.
            const Uint32 prefix = volume_bytes / 4096 * 4096;
            return volume_buffer_.reserve( device, volume_bytes, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
                                           16 * 1024 * 1024 ) &&
                   volume_buffer_.stage_delta( volume_->data(), volume_bytes, { prefix, 4096, volume_ } ) &&
                   jobs_buffer_.reserve( device, job_bytes, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ ) &&
                   jobs_buffer_.stage_delta( jobs_.data(), job_bytes );
        }
        bool record_uploads( SDL_GPUCopyPass *copy ) {
            return volume_buffer_.record_delta( copy ) && jobs_buffer_.record_delta( copy );
        }
        Uint32 group_count() const {
            return static_cast<Uint32>( jobs_.size() );
        }
        Uint32 upload_bytes() const {
            return volume_buffer_.delta_bytes() + jobs_buffer_.delta_bytes();
        }
        Uint32 upload_copies() const {
            return volume_buffer_.delta_copy_count() + jobs_buffer_.delta_copy_count();
        }
        bool can_reuse_output( bool instances_changed ) const {
            return output_valid_ && !instances_changed &&
                   !volume_buffer_.delta_bytes() && !jobs_buffer_.delta_bytes() &&
                   uniforms_.origin_delta == submitted_uniforms_.origin_delta &&
                   uniforms_.extent == submitted_uniforms_.extent &&
                   uniforms_.anchor_floor == submitted_uniforms_.anchor_floor;
        }
        bool dispatch( SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *instances ) {
            if( !instances || !pipeline_ || !output_ ) {
                return false;
            }
            SDL_GPUStorageBufferReadWriteBinding output{};
            output.buffer = output_;
            auto *pass = SDL_BeginGPUComputePass( cmd, nullptr, 0, &output, 1 );
            if( !pass ) {
                return false;
            }
            const std::array<SDL_GPUBuffer *, 3> inputs{ instances, volume_buffer_.get(), jobs_buffer_.get() };
            SDL_BindGPUComputePipeline( pass, pipeline_ );
            SDL_BindGPUComputeStorageBuffers( pass, 0, inputs.data(), inputs.size() );
            SDL_PushGPUComputeUniformData( cmd, 0, &uniforms_, sizeof( uniforms_ ) );
            SDL_DispatchGPUCompute( pass, jobs_.size(), 1, 1 );
            SDL_EndGPUComputePass( pass );
            return true;
        }
        SDL_GPUBuffer *output() const { return output_; }
        void commit() {
            volume_buffer_.commit_delta();
            jobs_buffer_.commit_delta();
            submitted_uniforms_ = uniforms_;
            output_valid_ = true;
        }
        void invalidate_output() { output_valid_ = false; }
        void disable() { disabled_ = true; }
    private:
        SDL_GPUDevice *device_ = nullptr;
        SDL_GPUComputePipeline *pipeline_ = nullptr;
        SDL_GPUBuffer *output_ = nullptr;
        Uint32 capacity_ = 0;
        bool disabled_ = false;
        bool output_valid_ = false;
        fp3d_gpu::upload_buffer volume_buffer_, jobs_buffer_;
        std::shared_ptr<const std::vector<Uint32>> volume_;
        std::vector<light_job> jobs_;
        light_compute_uniforms uniforms_{};
        light_compute_uniforms submitted_uniforms_{};
};

} // namespace fp3d_iris
#endif
#endif
