#pragma once
#ifndef CATA_SRC_FP3D_MATERIAL_WORKER_H
#define CATA_SRC_FP3D_MATERIAL_WORKER_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "fp3d_materials.h"

namespace fp3d_materials
{
// The renderer owns the GPU transfer buffer and both atlas caches. This
// worker sees one copied readback at a time, never a mapped pointer.
class auxiliary_worker
{
    public:
        static constexpr int edge = 64;
        static constexpr int tile_bytes = edge * edge * 4;
        struct tile {
            unsigned slot;
            std::string key;
            fp3d_material_aux::maps data;
        };
        struct batch {
            unsigned revision;
            std::vector<tile> tiles;
        };

        auxiliary_worker() = default;
        auxiliary_worker( const auxiliary_worker & ) = delete;
        auxiliary_worker &operator=( const auxiliary_worker & ) = delete;

        ~auxiliary_worker() {
            if( thread_.joinable() ) {
                {
                    std::lock_guard lock( mutex_ );
                    stopping_ = true;
                }
                wake_.notify_one();
                thread_.join();
            }
        }

        // Only the render thread calls submit, take and busy. A completed
        // result still occupies the slot until the renderer consumes it.
        bool busy() const {
            return busy_;
        }

        bool submit( batch input, const std::uint8_t *pixels ) {
            if( busy_ || !pixels || input.tiles.empty() || input.tiles.size() > auxiliary_read_limit ) {
                return false;
            }
            try {
                if( !thread_.joinable() ) {
                    thread_ = std::thread( [this] { run(); } );
                }
                std::vector<std::uint8_t> copy( pixels, pixels + tile_bytes * input.tiles.size() );
                {
                    std::lock_guard lock( mutex_ );
                    queued_.emplace( job{ std::move( input ), std::move( copy ) } );
                    busy_ = true;
                }
                wake_.notify_one();
                return true;
            } catch( ... ) {
                return false;
            }
        }

        std::optional<batch> take() {
            if( !busy_ ) {
                return std::nullopt;
            }
            std::lock_guard lock( mutex_ );
            if( !finished_ ) {
                return std::nullopt;
            }
            busy_ = false;
            return std::exchange( finished_, std::nullopt );
        }

    private:
        struct job {
            batch input;
            std::vector<std::uint8_t> pixels;
        };

        void run() {
            for( ;; ) {
                std::unique_lock lock( mutex_ );
                wake_.wait( lock, [&] { return stopping_ || queued_; } );
                if( stopping_ ) {
                    return;
                }
                job work = std::move( *queued_ );
                queued_.reset();
                lock.unlock();
                try {
                    for( std::size_t i = 0; i < work.input.tiles.size(); ++i ) {
                        auto &tile = work.input.tiles[i];
                        tile.data = fp3d_material_aux::generate( tile.key,
                                    work.pixels.data() + i * tile_bytes, edge, edge, edge * 4 );
                    }
                } catch( ... ) {
                    // Publish no partial tiles. The atlas cursor will retry.
                    work.input.tiles.clear();
                }
                lock.lock();
                finished_ = std::move( work.input );
            }
        }

        bool busy_ = false;
        bool stopping_ = false;
        std::mutex mutex_;
        std::condition_variable wake_;
        std::optional<job> queued_;
        std::optional<batch> finished_;
        std::thread thread_;
};

void publish_auxiliary( auxiliary_worker::batch batch );
void process_auxiliary( unsigned revision, const std::vector<unsigned> &slots,
                        const std::uint8_t *pixels, auxiliary_worker *worker );
} // namespace fp3d_materials
#endif
#endif // CATA_SRC_FP3D_MATERIAL_WORKER_H
