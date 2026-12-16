#pragma once
#ifndef CATA_SRC_FP3D_GPU_TIMESTAMPS_H
#define CATA_SRC_FP3D_GPU_TIMESTAMPS_H

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fp3d_regression
{

inline bool gpu_timestamps_requested()
{
    static const bool requested = [] {
        const char *setting = std::getenv( "CDDA_QA_D3D12_TIMESTAMPS" );
        return setting && std::string_view( setting ) == "1";
    }();
    return requested;
}

struct gpu_time_batch {
    struct stage {
        std::string program;
        bool skipped = false;
    };
    const char *status = "unavailable";
    Uint64 hz = 0;
    unsigned omitted = 0;
    bool has_copy = false;
    std::vector<stage> stages;
    std::vector<Uint64> ticks;

    // First and last timestamps enclose the world list. In between, each
    // completed pass owns two adjacent timestamps in recording order.
    // The main copy pass, if recorded, precedes all Iris stages.
    bool decode( std::vector<Uint64> values ) {
        ticks.clear();
        if( !hz || values.size() != 2 + 2 * stages.size() ||
            !std::is_sorted( values.begin(), values.end() ) ) {
            status = "invalid";
            return false;
        }
        ticks = std::move( values );
        status = "ready";
        return true;
    }

    std::optional<double> copy_milliseconds() const {
        return has_copy ? milliseconds( 1 ) : std::nullopt;
    }

    std::optional<double> iris_milliseconds( size_t pair, std::string_view program, bool skipped ) const {
        // Do not use a program name or recording completion order as the key.
        // Recursive graphs and duplicate programs can share both a frame and a list.
        if( pair <= static_cast<size_t>( has_copy ) || pair > stages.size() ||
            stages[pair - 1].program != program || stages[pair - 1].skipped != skipped ) {
            return std::nullopt;
        }
        return milliseconds( pair );
    }

    std::optional<double> milliseconds( size_t index = 0 ) const {
        if( ticks.empty() || index > stages.size() ) {
            return std::nullopt;
        }
        const Uint64 delta = index ? ticks[2 * index] - ticks[2 * index - 1] :
                             ticks.back() - ticks.front();
        return static_cast<double>( delta ) * 1000.0 / hz;
    }
};

// One list in flight per live_world. Its existing SDL fence guards reuse.
// The application never interprets SDL objects as native D3D12 handles.
class gpu_queries
{
    public:
        using bridge = bool ( SDLCALL * )( SDL_GPUDevice *, SDL_GPUCommandBuffer *, void **,
                                           Uint32, Uint32, Uint64 * );
        enum operation : Uint32 { allocate, stamp, resolve, read, release };
        static constexpr Uint32 max_iris_stages = 256;
        static constexpr Uint32 capacity = 2 * ( 1 + 1 + max_iris_stages );

        gpu_queries() = default;
        gpu_queries( const gpu_queries & ) = delete;
        gpu_queries &operator=( const gpu_queries & ) = delete;
        ~gpu_queries() {
            if( storage ) {
                call( device, nullptr, &storage, release, 0, nullptr );
            }
        }

        static bridge lookup( SDL_GPUDevice *device ) {
            const auto props = SDL_GetGPUDeviceProperties( device );
            return props ? reinterpret_cast<bridge>( SDL_GetPointerProperty(
                        props, "cdda.gpu.d3d12.timestamps.v1", nullptr ) ) : nullptr;
        }

        bool begin( SDL_GPUDevice *owner, SDL_GPUCommandBuffer *cmd, bridge backend ) {
            if( pending || !owner || !cmd || ( device && device != owner ) ) {
                return false;
            }
            // Discard any partial batch left by a cancelled command list.
            batch = std::make_shared<gpu_time_batch>();
            command = cmd;
            count = 0;
            open = false;
            recording = false;
            if( !device ) {
                device = owner;
                call = backend;
                if( call && !call( device, command, &storage, allocate, capacity, &frequency ) ) {
                    frequency = 0;
                }
            }
            if( !storage || !frequency ) {
                return false;
            }
            batch->hz = frequency;
            recording = true;
            return write_stamp();
        }

        bool begin_copy( SDL_GPUCommandBuffer *cmd ) {
            if( !recording || !batch->stages.empty() || !begin_stage( cmd, "world_copy" ) ) {
                return false;
            }
            batch->has_copy = true;
            return true;
        }

        size_t begin_stage( SDL_GPUCommandBuffer *cmd, const std::string &program ) {
            if( !recording || command != cmd ) {
                return 0;
            }
            // Reserve the final timestamp even if a pack has many programs.
            if( open || batch->stages.size() >= max_iris_stages + batch->has_copy ||
                count + 3 > capacity ) {
                ++batch->omitted;
                return 0;
            }
            if( !write_stamp() ) {
                return 0;
            }
            batch->stages.push_back( { program } );
            open = true;
            return batch->stages.size();
        }

        void end_stage( bool skipped ) {
            if( recording && open ) {
                batch->stages.back().skipped = skipped;
                open = false;
                write_stamp();
            }
        }

        void finish() {
            if( recording && ( open || !write_stamp() ||
                               !call( device, command, &storage, resolve, count, nullptr ) ) ) {
                batch->status = "record_failed";
                recording = false;
            }
            command = nullptr;
        }

        std::shared_ptr<gpu_time_batch> submitted() {
            if( recording && !command ) {
                batch->status = "pending";
                pending = batch;
            }
            recording = false;
            return std::exchange( batch, nullptr );
        }

        void collect_completed() {
            if( !pending ) {
                return;
            }
            auto complete = std::exchange( pending, nullptr );
            std::vector<Uint64> ticks( count );
            if( call( device, nullptr, &storage, read, count, ticks.data() ) ) {
                complete->decode( std::move( ticks ) );
            } else {
                complete->status = "read_failed";
            }
        }

    private:
        bool write_stamp() {
            if( !call( device, command, &storage, stamp, count, nullptr ) ) {
                batch->status = "record_failed";
                recording = false;
                return false;
            }
            ++count;
            return true;
        }
        bridge call = nullptr;
        SDL_GPUDevice *device = nullptr;
        SDL_GPUCommandBuffer *command = nullptr;
        void *storage = nullptr;
        Uint64 frequency = 0;
        Uint32 count = 0;
        bool open = false;
        bool recording = false;
        std::shared_ptr<gpu_time_batch> batch;
        std::shared_ptr<gpu_time_batch> pending;
};
} // namespace fp3d_regression
#endif
