#pragma once
#ifndef CATA_SRC_FP3D_CELL_INDEX_H
#define CATA_SRC_FP3D_CELL_INDEX_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

#include "fp3d_snapshot.h"

// Compact scenes keep a stamped grid of offsets into the current snapshot.
// Sparse scenes avoid allocating their entire bounding volume.
class fp3d_cell_index
{
    private:
        std::vector<uint64_t> dense;
        const fp3d_snapshot::cell *bound_tiles = nullptr;
        uint32_t generation = 0;
        std::unordered_map<tripoint_abs_ms, size_t> sparse;
        tripoint_abs_ms origin;
        size_t width = 0;
        size_t height = 0;
        size_t depth = 0;

        size_t dense_slot( const tripoint_abs_ms &p ) const {
            const int64_t x = int64_t( p.x() ) - origin.x();
            const int64_t y = int64_t( p.y() ) - origin.y();
            const int64_t z = int64_t( p.z() ) - origin.z();
            if( x < 0 || y < 0 || z < 0 || uint64_t( x ) >= width ||
                uint64_t( y ) >= height || uint64_t( z ) >= depth ) {
                return dense.size();
            }
            return ( z * height + y ) * width + x;
        }

        template<typename Position, typename Stop>
        bool fill_dense( size_t count, const Position &position, const Stop &stop ) {
            if( ++generation == 0 ) {
                std::fill( dense.begin(), dense.end(), uint64_t{0} );
                ++generation;
            }
            const uint64_t stamp = uint64_t( generation ) << 32;
            for( size_t i = 0; i < count; ++i ) {
                if( i % 512 == 0 && stop() ) {
                    return false;
                }
                const size_t slot = dense_slot( position( i ) );
                if( slot == dense.size() ) {
                    return false;
                }
                auto &entry = dense[slot];
                if( entry >> 32 != generation ) {
                    entry = stamp | i;
                }
            }
            return true;
        }

    public:
        void clear() {
            dense.clear();
            sparse.clear();
            bound_tiles = nullptr;
            generation = 0;
            width = height = depth = 0;
        }

    private:
        template<typename Position, typename Stop>
        bool rebuild_impl( size_t count, const Position &position, const Stop &stop ) {
            bound_tiles = nullptr;
            if( count == 0 ) {
                clear();
                return true;
            }
            constexpr size_t capacity = 2 * 1024 * 1024;
            const size_t limit = std::min( capacity, std::max( size_t( 1024 ),
                                          std::min( count, capacity / 8 ) * 8 ) );
            const bool indexes_fit = count <= std::numeric_limits<uint32_t>::max();
            if( indexes_fit && !dense.empty() && dense.size() <= limit && fill_dense( count, position, stop ) ) {
                return true;
            }
            clear();
            int xmin = position( 0 ).x(), xmax = xmin;
            int ymin = position( 0 ).y(), ymax = ymin;
            int zmin = position( 0 ).z(), zmax = zmin;
            for( size_t i = 0; i < count; ++i ) {
                if( i % 512 == 0 && stop() ) {
                    return false;
                }
                const auto &p = position( i );
                xmin = std::min( xmin, p.x() );
                xmax = std::max( xmax, p.x() );
                ymin = std::min( ymin, p.y() );
                ymax = std::max( ymax, p.y() );
                zmin = std::min( zmin, p.z() );
                zmax = std::max( zmax, p.z() );
            }
            const uint64_t w = int64_t( xmax ) - xmin + 1;
            const uint64_t h = int64_t( ymax ) - ymin + 1;
            const uint64_t d = int64_t( zmax ) - zmin + 1;
            // Divide before multiplying so even extreme coordinates are safe.
            const auto fits = [&]( uint64_t padded_w, uint64_t padded_h ) {
                return padded_w <= limit && padded_h <= limit / padded_w &&
                       d <= limit / ( padded_w * padded_h );
            };
            if( stop() ) {
                return false;
            }
            if( indexes_fit && fits( w, h ) ) {
                // Keep room for a map-window shift without clearing or refitting the grid.
                constexpr int padding = 16;
                const bool use_padding = xmin >= std::numeric_limits<int>::min() + padding &&
                                         ymin >= std::numeric_limits<int>::min() + padding &&
                                         xmax <= std::numeric_limits<int>::max() - padding &&
                                         ymax <= std::numeric_limits<int>::max() - padding &&
                                         fits( w + 2 * padding, h + 2 * padding );
                const int margin = use_padding ? padding : 0;
                origin = tripoint_abs_ms( xmin - margin, ymin - margin, zmin );
                width = w + 2 * margin;
                height = h + 2 * margin;
                depth = d;
                dense.assign( width * height * depth, uint64_t{0} );
                return fill_dense( count, position, stop );
            } else {
                sparse.reserve( count );
                for( size_t i = 0; i < count; ++i ) {
                    if( i % 512 == 0 && stop() ) {
                        return false;
                    }
                    sparse.emplace( position( i ), i );
                }
            }
            return true;
        }

    public:
        void rebuild( const std::vector<fp3d_snapshot::cell> &tiles ) {
            rebuild_impl( tiles.size(), [&]( size_t i ) -> const tripoint_abs_ms & {
                return tiles[i].position;
            }, [] { return false; } );
            bind( tiles );
        }

        // This phase uses copied coordinates and never retains live pointers.
        template<typename Stop>
        bool rebuild_positions( const std::vector<tripoint_abs_ms> &positions, const Stop &stop ) {
            if( rebuild_impl( positions.size(), [&]( size_t i ) -> const tripoint_abs_ms & {
                return positions[i];
            }, stop ) ) {
                return true;
            }
            clear();
            return false;
        }

        void rebuild_positions( const std::vector<tripoint_abs_ms> &positions ) {
            rebuild_positions( positions, [] { return false; } );
        }

        void bind( const std::vector<fp3d_snapshot::cell> &tiles ) {
            bound_tiles = tiles.data();
        }

        // Worker-side query: no scene allocation needs to be bound here.
        std::optional<size_t> ordinal( const tripoint_abs_ms &p ) const {
            if( !dense.empty() ) {
                const size_t slot = dense_slot( p );
                if( slot == dense.size() || dense[slot] >> 32 != generation ) {
                    return std::nullopt;
                }
                return static_cast<uint32_t>( dense[slot] );
            }
            const auto it = sparse.find( p );
            return it == sparse.end() ? std::nullopt : std::optional( it->second );
        }

        const fp3d_snapshot::cell *get( const tripoint_abs_ms &p ) const {
            if( !bound_tiles ) {
                return nullptr;
            }
            const auto index = ordinal( p );
            return index ? bound_tiles + *index : nullptr;
        }
};

#endif // TILES && ENABLE_FP3D
#endif // CATA_SRC_FP3D_CELL_INDEX_H
