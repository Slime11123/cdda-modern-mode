#pragma once
#ifndef CATA_SRC_FP3D_SHORE_CACHE_H
#define CATA_SRC_FP3D_SHORE_CACHE_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>

// Each bit represents one known water or shore cell in an 8 by 8 map block.
// Block coordinates are in units of blocks, with an independent key per level.
template<typename Point>
class fp3d_shore_cache
{
    public:
        using mask = std::uint64_t;
        using blocks = std::unordered_map<Point, mask>;
        static constexpr int width = 8;

        static Point block_of( const Point &p ) {
            return Point( floor_block( p.x() ), floor_block( p.y() ), p.z() );
        }

        static mask cell_bit( const Point &p ) {
            const int x = p.x() - floor_block( p.x() ) * width;
            const int y = p.y() - floor_block( p.y() ) * width;
            return mask{1} << ( y * width + x );
        }

        // A background page plan has a complete water map and no previous
        // generation to diff. Scatter each block directly into its own and
        // adjacent shore masks. Publish only a complete generation.
        template<typename Stop>
        bool rebuild( blocks next_water, const Stop &stop ) {
            if( stop() ) {
                return false;
            }
            blocks next_shore;
            next_shore.reserve( next_water.size() );
            std::size_t processed = 0;
            for( const auto &[key, water] : next_water ) {
                if( water ) {
                    next_shore[key] |= interior( water );
                    if( water & ( east | west | north | south ) ) {
                        const auto edges = neighbours( key );
                        if( water & east ) {
                            next_shore[edges[0]] |= ( water & east ) >> ( width - 1 );
                        }
                        if( water & west ) {
                            next_shore[edges[1]] |= ( water & west ) << ( width - 1 );
                        }
                        if( water & north ) {
                            next_shore[edges[2]] |= water << ( 64 - width );
                        }
                        if( water & south ) {
                            next_shore[edges[3]] |= water >> ( 64 - width );
                        }
                    }
                }
                if( ++processed % 512 == 0 && stop() ) {
                    return false;
                }
            }
            if( stop() ) {
                return false;
            }
            water_ = std::move( next_water );
            shore_ = std::move( next_shore );
            return true;
        }

        // This returns the number of affected blocks, including empty blocks
        // whose shore cells may be queried by a construction preview.
        std::size_t update( blocks next_water ) {
            std::unordered_set<Point> dirty;
            const auto mark_changed = [&]( const Point &key, mask changed ) {
                if( !changed ) {
                    return;
                }
                dirty.insert( key );
                const auto edges = neighbours( key );
                const std::array<mask, 4> boundaries{ east, west, north, south };
                for( std::size_t i = 0; i < boundaries.size(); ++i ) {
                    if( changed & boundaries[i] ) {
                        dirty.insert( edges[i] );
                    }
                }
            };
            for( const auto &[key, contents] : water_ ) {
                mark_changed( key, contents ^ get( next_water, key ) );
            }
            for( const auto &[key, contents] : next_water ) {
                if( !water_.count( key ) ) {
                    mark_changed( key, contents );
                }
            }
            for( const auto &key : dirty ) {
                const auto edges = neighbours( key );
                const mask center = get( next_water, key );
                const mask shore = interior( center ) |
                                   ( ( get( next_water, edges[0] ) & west ) << ( width - 1 ) ) |
                                   ( ( get( next_water, edges[1] ) & east ) >> ( width - 1 ) ) |
                                   ( get( next_water, edges[2] ) >> ( 64 - width ) ) |
                                   ( get( next_water, edges[3] ) << ( 64 - width ) );
                if( shore ) {
                    shore_[key] = shore;
                } else {
                    shore_.erase( key );
                }
            }
            water_ = std::move( next_water );
            return dirty.size();
        }

        mask shore_in( const Point &block ) const {
            return get( shore_, block );
        }

    private:
        static constexpr mask west = 0x0101010101010101ULL;
        static constexpr mask east = 0x8080808080808080ULL;
        static constexpr mask north = 0xffULL;
        static constexpr mask south = north << ( 64 - width );

        static constexpr mask interior( mask water ) {
            return ( ( water >> 1 ) & ~east ) | ( ( water << 1 ) & ~west ) |
                   ( water << width ) | ( water >> width );
        }

        static int floor_block( int coordinate ) {
            return coordinate / width - ( coordinate % width < 0 );
        }

        static std::array<Point, 4> neighbours( const Point &key ) {
            return { Point( key.x() + 1, key.y(), key.z() ), Point( key.x() - 1, key.y(), key.z() ),
                     Point( key.x(), key.y() - 1, key.z() ), Point( key.x(), key.y() + 1, key.z() ) };
        }

        static mask get( const blocks &source, const Point &key ) {
            const auto found = source.find( key );
            return found == source.end() ? 0 : found->second;
        }

        blocks water_;
        blocks shore_;
};

#endif // CATA_SRC_FP3D_SHORE_CACHE_H
