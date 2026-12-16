#pragma once
#ifndef CATA_SRC_FP3D_FRAME_STATISTICS_H
#define CATA_SRC_FP3D_FRAME_STATISTICS_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <numeric>
#include <vector>

namespace fp3d_regression
{
// A quoted field can contain commas, quotes and line breaks, e.g. a GPU
// description or a user-supplied scenario label.
inline std::string csv_field( std::string_view value )
{
    std::string result( 1, '"' );
    for( char c : value ) {
        if( c == '"' ) {
            result += '"';
        }
        result += c;
    }
    result += '"';
    return result;
}

// One interval between successful presents. There may be several fixed
// steps, zero world submissions, or multiple passes within this interval.
struct frame_work {
    std::string view;
    const char *mode = "unknown";
    float turn_duration = 0;
    int day_minutes = 0;
    std::optional<double> cpu_ms;
    unsigned steps = 0;
    double simulation_ms = 0;
    double dropped_ms = 0;
    double snapshot_ms = 0;
    double scene_ms = 0;
    double terrain_index_ms = 0;
    double terrain_gather_ms = 0;
    double landscape_gather_ms = 0;
    double mesh_stage_ms = 0;
    std::uint64_t static_hits = 0;
    std::uint64_t static_builds = 0;
    double swapchain_ms = 0;
    unsigned submissions = 0;
    std::uint64_t upload_bytes = 0;
    std::uint64_t draws = 0;
    std::uint64_t visible_chunks = 0;
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    double gpu_ms = 0;
    double copy_gpu_ms = 0;
    unsigned timed_submissions = 0;
    unsigned timed_copies = 0;

    void set_cpu_time( std::optional<std::uint64_t> before, std::optional<std::uint64_t> after ) {
        if( before && after && *after >= *before ) {
            cpu_ms = static_cast<double>( *after - *before ) / 10000.0;
        } else {
            cpu_ms.reset();
        }
    }

    std::optional<double> gpu_duration() const {
        if( !submissions || submissions != timed_submissions ) {
            return std::nullopt;
        }
        return gpu_ms;
    }

    std::optional<double> copy_gpu_duration() const {
        if( !submissions || submissions != timed_copies ) {
            return std::nullopt;
        }
        return copy_gpu_ms;
    }

    static std::optional<double> hit_ratio( std::uint64_t reused, std::uint64_t built ) {
        if( !reused && !built ) {
            return std::nullopt;
        }
        return static_cast<double>( reused ) / ( static_cast<double>( reused ) + built );
    }

    std::optional<double> mesh_hit_ratio() const {
        return hit_ratio( hits, misses );
    }

    std::optional<double> static_draw_hit_ratio() const {
        return hit_ratio( static_hits, static_builds );
    }
};

struct frame_statistics {
    std::size_t samples = 0;
    std::size_t slow_percent = 0;
    std::size_t slow_per_mille = 0;
    double mean_ms = 0;
    double max_ms = 0;
    double average_fps = 0;
    double low_1_fps = 0;
    double low_01_fps = 0;
    double p50_ms = 0;
    double p95_ms = 0;
    double p99_ms = 0;
};

inline frame_statistics summarize_frames( std::vector<double> intervals_ms )
{
    frame_statistics result;
    const std::size_t n = intervals_ms.size();
    if( !n ) {
        return result;
    }
    std::sort( intervals_ms.begin(), intervals_ms.end() );
    // Use the rate over the slowest N frames, including the fractional
    // boundary frame in full. Keep the trace itself in presentation order.
    const auto rate = [&]( std::size_t count ) {
        const double ms = std::accumulate( intervals_ms.end() - count, intervals_ms.end(), 0.0 );
        return ms > 0 ? 1000.0 * count / ms : 0.0;
    };
    result.samples = n;
    result.slow_percent = ( n + 99 ) / 100;
    result.slow_per_mille = ( n + 999 ) / 1000;
    result.mean_ms = std::accumulate( intervals_ms.begin(), intervals_ms.end(), 0.0 ) / n;
    result.max_ms = intervals_ms.back();
    result.average_fps = result.mean_ms > 0 ? 1000.0 / result.mean_ms : 0.0;
    result.low_1_fps = rate( result.slow_percent );
    result.low_01_fps = rate( result.slow_per_mille );
    result.p50_ms = intervals_ms[n - 1 - n / 2];
    result.p95_ms = intervals_ms[n - 1 - n / 20];
    result.p99_ms = intervals_ms[n - 1 - n / 100];
    return result;
}
} // namespace fp3d_regression
#endif
