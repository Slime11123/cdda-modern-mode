#pragma once
#ifndef CATA_SRC_FP3D_TERRAIN_WORKER_H
#define CATA_SRC_FP3D_TERRAIN_WORKER_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "fp3d_cell_index.h"
#include "fp3d_shore_cache.h"

// The producer and consumer are the render thread. The worker sees only owned
// coordinates and scalar geometry hints. It never reads map state, options,
// tiles, material atlases or GPU handles.
class fp3d_terrain_worker
{
    public:
        using key = std::pair<unsigned, std::size_t>; // geometry generation + size
        static constexpr std::size_t max_cells = 128 * 1024;
        using shore_cache = fp3d_shore_cache<tripoint_abs_ms>;
        static constexpr float page_margin = 5.f;
        static constexpr float minimum_cell_radius = 3.5f;
        struct cell_hint {
            float vegetation_height = 0;
            bool water_surface = false;
            bool exterior_only = false;
            bool plain = false;
            bool photon = false;
        };
        using hints_ptr = std::shared_ptr<const std::vector<cell_hint>>;
        struct page {
            tripoint_abs_ms key;
            float radius = page_margin + minimum_cell_radius;
            shore_cache::mask occupied = 0;
            bool duplicates = false;
            bool any_plain = false;
            bool all_plain = true;
            bool all_photon = true;
        };
        struct span {
            size_t first;
            size_t end;
            size_t chunk_index;
        };
        struct page_plan {
            std::vector<page> pages;
            std::vector<span> spans;
            std::vector<bool> plain_cells;
            shore_cache shore;
        };
        struct prepared {
            fp3d_cell_index cells;
            std::optional<page_plan> plan;
        };

        fp3d_terrain_worker() = default;
        fp3d_terrain_worker( const fp3d_terrain_worker & ) = delete;
        fp3d_terrain_worker &operator=( const fp3d_terrain_worker & ) = delete;

        ~fp3d_terrain_worker() {
            {
                std::lock_guard lock( mutex_ );
                stopping_ = true;
                serial_.fetch_add( 1, std::memory_order_relaxed );
                pending_.reset();
            }
            ready_.notify_one();
            if( thread_.joinable() ) {
                thread_.join();
            }
        }

        bool submit( key id, std::vector<tripoint_abs_ms> positions, hints_ptr hints = {} ) {
            if( id.first == 0 || positions.empty() || id.second != positions.size() ||
                positions.size() > max_cells || ( hints && hints->size() != positions.size() ) ) {
                return false;
            }
            std::lock_guard lock( mutex_ );
            if( !thread_.joinable() ) {
                try {
                    thread_ = std::thread( [this] { run(); } );
                } catch( ... ) {
                    return false;
                }
            }
            serial_.fetch_add( 1, std::memory_order_relaxed );
            pending_.emplace( job{ id, serial_.load( std::memory_order_relaxed ),
                                  std::move( positions ), std::move( hints ) } );
            result_.reset();
            ready_.notify_one();
            return true;
        }

        void cancel() {
            std::lock_guard lock( mutex_ );
            serial_.fetch_add( 1, std::memory_order_relaxed );
            pending_.reset();
            result_.reset();
        }

        bool has_result( key id ) {
            std::lock_guard lock( mutex_ );
            return result_ && result_->first == id && !planning_;
        }

        std::optional<fp3d_cell_index> take( key id ) {
            auto result = take_prepared( id );
            return result ? std::optional( std::move( result->cells ) ) : std::nullopt;
        }

        std::optional<prepared> take_prepared( key id ) {
            std::lock_guard lock( mutex_ );
            if( result_ && result_->first == id ) {
                // The index is higher priority than the optional page plan.
                // Taking it early cancels the rest of this generation.
                if( planning_ ) {
                    serial_.fetch_add( 1, std::memory_order_relaxed );
                }
                auto index = std::move( result_->second );
                result_.reset();
                return index;
            }
            return std::nullopt;
        }

    private:
        struct job {
            key id;
            std::uint64_t serial;
            std::vector<tripoint_abs_ms> positions;
            hints_ptr hints;
        };

        std::optional<page_plan> plan_pages( const job &work ) const {
            page_plan plan;
            plan.plain_cells.reserve( work.positions.size() );
            shore_cache::blocks water;
            std::unordered_map<tripoint_abs_ms, size_t> page_positions;
            tripoint_abs_ms previous;
            size_t page_index = 0;
            for( size_t i = 0; i < work.positions.size(); ++i ) {
                if( i % 512 == 0 && work.serial != serial_.load( std::memory_order_relaxed ) ) {
                    return std::nullopt;
                }
                const auto &position = work.positions[i];
                const auto &hint = ( *work.hints )[i];
                const auto key = shore_cache::block_of( position );
                if( i == 0 || previous != key ) {
                    previous = key;
                    const auto [slot, inserted] = page_positions.try_emplace( key, plan.pages.size() );
                    if( inserted ) {
                        plan.pages.push_back( page{ key } );
                    }
                    page_index = slot->second;
                    if( !plan.spans.empty() ) {
                        plan.spans.back().end = i;
                    }
                    plan.spans.push_back( { i, work.positions.size(), page_index } );
                }
                auto &page = plan.pages[page_index];
                // Every occurrence affects culling, including duplicates and
                // rows that revisit an earlier page. Only water is first-wins.
                plan.plain_cells.push_back( hint.plain );
                page.any_plain |= hint.plain;
                page.all_plain &= hint.plain;
                page.all_photon &= hint.plain && hint.photon;
                const auto bit = shore_cache::cell_bit( position );
                // Match the index's first occurrence rule without reading it
                // after ownership has passed to the render thread.
                const bool duplicate = ( page.occupied & bit ) != 0;
                page.duplicates |= duplicate;
                page.occupied |= bit;
                page.radius = std::max( page.radius, page_margin +
                                        ( hint.vegetation_height + .5f ) );
                if( hint.water_surface && !hint.exterior_only && !duplicate ) {
                    water[key] |= bit;
                }
            }
            if( !plan.shore.rebuild( std::move( water ), [&]() {
                return work.serial != serial_.load( std::memory_order_relaxed );
            } ) ) {
                return std::nullopt;
            }
            return plan;
        }

        void run() {
            for( ;; ) {
                std::optional<job> work;
                {
                    std::unique_lock lock( mutex_ );
                    ready_.wait( lock, [&] { return stopping_ || pending_.has_value(); } );
                    if( stopping_ ) {
                        return;
                    }
                    work = std::move( pending_ );
                    pending_.reset();
                }
                try {
                    prepared value;
                    const auto obsolete = [&]() {
                        return work->serial != serial_.load( std::memory_order_relaxed );
                    };
                    if( !value.cells.rebuild_positions( work->positions, obsolete ) ) {
                        continue;
                    }
                    {
                        std::lock_guard lock( mutex_ );
                        if( stopping_ || obsolete() ) {
                            continue;
                        }
                        result_.emplace( work->id, std::move( value ) );
                        planning_ = static_cast<bool>( work->hints );
                        if( !planning_ ) {
                            continue;
                        }
                    }
                    auto plan = plan_pages( *work );
                    std::lock_guard lock( mutex_ );
                    if( !stopping_ && !obsolete() && result_ ) {
                        result_->second.plan = std::move( plan );
                        planning_ = false;
                    }
                } catch( ... ) {
                    // A failed optional plan still leaves a usable index.
                    std::lock_guard lock( mutex_ );
                    if( work->serial == serial_.load( std::memory_order_relaxed ) ) {
                        planning_ = false;
                    }
                }
            }
        }

        std::mutex mutex_;
        std::condition_variable ready_;
        bool stopping_ = false;
        bool planning_ = false;
        std::atomic<std::uint64_t> serial_{ 0 };
        std::optional<job> pending_;
        std::optional<std::pair<key, prepared>> result_;
        std::thread thread_;
};
#endif // TILES && ENABLE_FP3D
#endif // CATA_SRC_FP3D_TERRAIN_WORKER_H
