#pragma once
#ifndef CATA_SRC_REALTIME_MAP_STREAM_H
#define CATA_SRC_REALTIME_MAP_STREAM_H

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "flexbuffer_json.h"
#include "json_loader.h"
#include "map_scale_constants.h"
#include "mapbuffer.h"
#include "submap.h"
#include "zzip.h"

// Owned by the active mapbuffer. The worker reads files into independent
// flexbuffers. Only the ordinary mapbuffer loader may instantiate game objects,
// run mapgen, register vehicles, advance time or consume gameplay RNG.
class realtime_map_stream
{
    using clock = std::chrono::steady_clock;
    using path = std::filesystem::path;
    using key = tripoint_abs_omt;
    static constexpr size_t max_file = 8 * 1024 * 1024;
    static constexpr size_t max_column = 12 * 1024 * 1024;
    static constexpr size_t max_cached = 32 * 1024 * 1024;
    static constexpr size_t max_columns = 96;
    static constexpr size_t max_pending = 6;

    struct stamp {
        std::filesystem::file_time_type time;
        std::uintmax_t size;
        bool operator==( const stamp &other ) const {
            return time == other.time && size == other.size;
        }
    };
    static std::optional<stamp> version( const path &p ) {
        std::error_code ec;
        const auto time = std::filesystem::last_write_time( p, ec );
        if( ec ) {
            return std::nullopt;
        }
        const auto size = std::filesystem::file_size( p, ec );
        if( ec ) {
            return std::nullopt;
        }
        return stamp{ time, size };
    }

    struct prepared {
        path file;
        stamp revision;
        std::optional<stamp> dictionary;
        size_t bytes;
        std::unique_ptr<JsonValue> json;
    };
    struct column {
        key id;
        std::map<int, prepared> levels;
        size_t bytes = 0;
        clock::time_point used;
    };
    struct route {
        tripoint_abs_sm center;
        int dx;
        int dy;
        int strips;
    };
    // Use actual travel, including reversing and skidding. Quantize only the
    // prediction, never simulation positions or camera coordinates.
    static std::vector<key> predict( const std::vector<route> &routes ) {
        std::vector<key> result;
        std::set<key> unique;
        // Give each player the centre of the next strip before its sides.
        // Cover both leading edges on diagonals and one extra submap for turns.
        for( int i = 1; i <= 8; ++i ) {
            for( int n = 0; n <= 2 * ( HALF_MAPSIZE + 1 ); ++n ) {
                const int side = n % 2 ? ( n + 1 ) / 2 : -n / 2;
                for( const auto &r : routes ) {
                    if( i > r.strips ) {
                        continue;
                    }
                    const int x = static_cast<int>( std::round( r.dx * i / 8.0 ) );
                    const int y = static_cast<int>( std::round( r.dy * i / 8.0 ) );
                    const int px = static_cast<int>( std::round( r.dx * ( i - 1 ) / 8.0 ) );
                    const int py = static_cast<int>( std::round( r.dy * ( i - 1 ) / 8.0 ) );
                    const auto add = [&]( int sx, int sy ) {
                        const key omt( project_to<coords::omt>( r.center + point( sx, sy ) ).xy(), 0 );
                        if( result.size() < max_columns && unique.insert( omt ).second ) {
                            result.push_back( omt );
                        }
                    };
                    if( x != px ) {
                        add( x + ( x > px ? HALF_MAPSIZE : -HALF_MAPSIZE ), y + side );
                    }
                    if( y != py ) {
                        add( x + side, y + ( y > py ? HALF_MAPSIZE : -HALF_MAPSIZE ) );
                    }
                    if( result.size() == max_columns ) {
                        return result;
                    }
                }
            }
        }
        return result;
    }

    const path root_;
    const bool compressed_;
    const path dictionary_;
    std::atomic<bool> stopping_{ false };
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<key> requests_;
    std::optional<key> active_;
    std::deque<column> finished_;
    size_t pending_bytes_ = 0;
    // Everything below except the thread object belongs to the main thread.
    std::map<std::uint64_t, mapbuffer::travel_sample> previous_;
    std::map<std::uint64_t, std::pair<route, clock::time_point>> routes_;
    std::map<key, column> ready_;
    std::vector<std::unique_ptr<submap>> blanks_;
    size_t cached_bytes_ = 0;
    clock::time_point next_plan_{};
    std::thread worker_;

    static std::string name( const tripoint &p ) {
        return std::to_string( p.x ) + "." + std::to_string( p.y ) + "." + std::to_string( p.z );
    }
    void read_level( column &out, int z ) const {
        const key level( out.id.xy(), z );
        const auto directory = root_ / "maps" / name( project_to<coords::seg>( level ).raw() );
        const auto entry = name( level.raw() ) + ".map";
        path file = directory;
        if( compressed_ ) {
            file += ".zzip";
        } else {
            file /= entry;
        }
        const auto before = version( file );
        if( !before || !before->size ) {
            return;
        }
        std::string bytes;
        std::optional<stamp> dict;
        if( compressed_ ) {
            dict = version( dictionary_ );
            if( !dict ) {
                return;
            }
            // read_file uses a private decoder and never maps for writing,
            // repairs an archive or touches the writable zzip context cache.
            const auto data = zzip::read_file( file, entry, dictionary_, max_file );
            if( data.empty() ) {
                return;
            }
            bytes.assign( reinterpret_cast<const char *>( data.data() ), data.size() );
        } else {
            if( before->size > max_file ) {
                return;
            }
            std::ifstream in( file, std::ios::binary );
            bytes.resize( before->size );
            if( !in.read( bytes.data(), static_cast<std::streamsize>( bytes.size() ) ) ) {
                return;
            }
        }
        if( out.bytes + bytes.size() > max_column || !( version( file ) == before ) ||
            ( compressed_ && !( version( dictionary_ ) == dict ) ) ) {
            return;
        }
        const size_t size = bytes.size();
        auto data = std::make_unique<JsonValue>( json_loader::from_string( std::move( bytes ) ) );
        out.levels.emplace( z, prepared{ file, *before, dict, size, std::move( data ) } );
        out.bytes += size;
    }
    void work() {
        while( !stopping_ ) {
            column out;
            {
                std::unique_lock<std::mutex> lock( mutex_ );
                wake_.wait( lock, [&]() {
                    return stopping_ || ( !requests_.empty() && finished_.size() < max_pending &&
                                          pending_bytes_ < max_column );
                } );
                if( stopping_ ) {
                    return;
                }
                out.id = requests_.front();
                requests_.pop_front();
                active_ = out.id;
            }
            // Surface first. Empty levels are normally omitted from saves.
            for( int i = 0; i < OVERMAP_LAYERS && !stopping_; ++i ) {
                const int z = i == 0 ? 0 : i <= OVERMAP_HEIGHT ? i : OVERMAP_HEIGHT - i;
                try {
                    read_level( out, z );
                } catch( const std::exception & ) {
                    // A failed speculation is a cache miss. Keep diagnosis
                    // and recovery on the regular authoritative load path.
                }
            }
            std::lock_guard<std::mutex> lock( mutex_ );
            active_.reset();
            pending_bytes_ += out.bytes;
            finished_.push_back( std::move( out ) );
        }
    }
    void collect( clock::time_point now ) {
        // Never wait for disk or decompression. Limit the work committed on
        // a simulation tick, even after a pause or a change in direction.
        for( int n = 0; n < 3; ++n ) {
            if( n > 0 && clock::now() - now >= std::chrono::microseconds( 500 ) ) {
                break;
            }
            column item;
            {
                std::lock_guard<std::mutex> lock( mutex_ );
                if( finished_.empty() ) {
                    break;
                }
                item = std::move( finished_.front() );
                finished_.pop_front();
                pending_bytes_ -= item.bytes;
            }
            wake_.notify_one();
            if( ready_.count( item.id ) ) {
                continue;
            }
            while( !ready_.empty() && ( ready_.size() >= max_columns ||
                                        cached_bytes_ + item.bytes > max_cached ) ) {
                const auto oldest = std::min_element( ready_.begin(), ready_.end(),
                []( const auto &a, const auto &b ) { return a.second.used < b.second.used; } );
                cached_bytes_ -= oldest->second.bytes;
                ready_.erase( oldest );
            }
            item.used = now;
            cached_bytes_ += item.bytes;
            ready_.emplace( item.id, std::move( item ) );
        }
    }
    public:
        realtime_map_stream( path root, bool compressed ) :
            root_( std::move( root ) ), compressed_( compressed ), dictionary_( root_ / "maps.dict" ),
            worker_( &realtime_map_stream::work, this ) {}
        ~realtime_map_stream() {
            {
                std::lock_guard<std::mutex> lock( mutex_ );
                stopping_ = true;
            }
            wake_.notify_one();
            worker_.join();
        }
        bool matches( const path &root, bool compressed ) const {
            return root == root_ && compressed == compressed_;
        }
        std::unique_ptr<submap> take_blank() {
            if( blanks_.empty() ) {
                return std::make_unique<submap>();
            }
            auto next = std::move( blanks_.back() );
            blanks_.pop_back();
            return next;
        }
        void advance( const std::vector<mapbuffer::travel_sample> &players, double seconds ) {
            const auto now = clock::now();
            collect( now );
            bool moving = false;
            for( const auto &p : players ) {
                auto [it, fresh] = previous_.try_emplace( p.id, p );
                const auto old = it->second;
                it->second = p;
                const double dx = p.x - old.x;
                const double dy = p.y - old.y;
                const double span = std::max( std::abs( dx ), std::abs( dy ) );
                if( fresh || p.tile.z() != old.tile.z() || !std::isfinite( dx ) ||
                    !std::isfinite( dy ) || span > 24 ) {
                    routes_.erase( p.id );
                    continue;
                }
                if( span < .001 ) {
                    continue;
                }
                moving = true;
                const double speed = p.kmh > 0 ? p.kmh : 3.6 * std::hypot( dx, dy ) / std::max( .001, seconds );
                const int strips = !p.driving ? ( p.running ? 2 : 1 ) :
                                   speed < 60 ? 3 : speed < 100 ? 4 : speed <= 150 ? 6 : 8;
                routes_[p.id] = { { project_to<coords::sm>( p.tile ),
                                    static_cast<int>( std::round( 8 * dx / span ) ),
                                    static_cast<int>( std::round( 8 * dy / span ) ), strips }, now };
            }
            // A full edge may need six quads across all storeys. Spread
            // only the construction of pristine, unregistered containers
            // across ticks. Terrain, last_touched, spawns and loaded objects
            // are still initialized at their original simulation point.
            constexpr size_t edge = 4 * ( HALF_MAPSIZE + 1 ) * OVERMAP_LAYERS;
            if( moving && blanks_.size() < edge ) {
                blanks_.reserve( edge );
                for( int n = 0; n < 32 && blanks_.size() < edge; ++n ) {
                    if( clock::now() - now >= std::chrono::microseconds( 500 ) ) {
                        break;
                    }
                    blanks_.push_back( std::make_unique<submap>() );
                }
            }
            if( now < next_plan_ ) {
                return;
            }
            next_plan_ = now + std::chrono::milliseconds( 60 );
            std::vector<route> routes;
            for( auto it = previous_.begin(); it != previous_.end(); ) {
                const auto id = it->first;
                if( std::none_of( players.begin(), players.end(),
                [&]( const auto &p ) { return p.id == id; } ) ) {
                    routes_.erase( id );
                    it = previous_.erase( it );
                } else {
                    const auto active = routes_.find( id );
                    if( active != routes_.end() && now - active->second.second < std::chrono::milliseconds( 350 ) ) {
                        routes.push_back( active->second.first );
                    }
                    ++it;
                }
            }
            const auto order = predict( routes );
            std::deque<key> jobs;
            for( const auto &id : order ) {
                auto cached = ready_.find( id );
                if( cached != ready_.end() ) {
                    cached->second.used = now;
                } else {
                    jobs.push_back( id );
                }
                if( jobs.size() >= 32 ) {
                    break;
                }
            }
            {
                std::lock_guard<std::mutex> lock( mutex_ );
                requests_.clear();
                for( const auto &id : jobs ) {
                    if( ( !active_ || *active_ != id ) &&
                        std::none_of( finished_.begin(), finished_.end(),
                    [&]( const column &col ) { return col.id == id; } ) ) {
                        requests_.push_back( id );
                    }
                }
            }
            if( !jobs.empty() ) {
                wake_.notify_one();
            }
        }
        std::unique_ptr<JsonValue> take( const key &level ) {
            const auto it = ready_.find( key( level.xy(), 0 ) );
            if( it == ready_.end() ) {
                return {};
            }
            auto &levels = it->second.levels;
            auto node = levels.extract( level.z() );
            if( node.empty() ) {
                return {};
            }
            auto &data = node.mapped();
            it->second.bytes -= data.bytes;
            cached_bytes_ -= data.bytes;
            if( !( version( data.file ) == data.revision ) ||
                ( compressed_ && !( version( dictionary_ ) == data.dictionary ) ) ) {
                return {};
            }
            return std::move( data.json );
        }
};

#endif
