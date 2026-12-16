#pragma once
#ifndef CATA_SRC_FP3D_DRAW_PROBE_H
#define CATA_SRC_FP3D_DRAW_PROBE_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fp3d_regression
{
// Classify only explicit shader names. A generic terrain pass may mix
// opaque and alpha-tested draws, so keep it under world geometry.
inline std::string_view iris_stage_group( std::string_view name, bool geometry )
{
    const auto starts = [&]( std::string_view prefix ) {
        return name.substr( 0, prefix.size() ) == prefix;
    };
    if( starts( "shadow" ) ) { return "shadow"; }
    if( starts( "final" ) ) { return "final"; }
    if( starts( "deferred" ) || starts( "prepare_light" ) ) { return "lighting"; }
    if( starts( "gbuffers_sky" ) || starts( "gbuffers_cloud" ) ) { return "sky"; }
    if( starts( "gbuffers_water" ) || starts( "dh_water" ) ) { return "water"; }
    if( name.find( "translucent" ) != name.npos || name == "gbuffers_weather" ) { return "transparent"; }
    if( name.find( "cutout" ) != name.npos ) { return "cutout"; }
    if( name == "gbuffers_terrain_solid" ) { return "opaque"; }
    if( starts( "composite" ) ) { return "post"; }
    return geometry ? "world" : "other";
}

struct iris_pass_cost {
    std::string program;
    std::string_view group;
    double record_cpu_ms;
    unsigned direct;
    unsigned indirect;
    std::uint64_t commands;
    unsigned dispatches;
    std::uint64_t copied_texels;
    bool skipped;
    // One-based timestamp pair within the submitted list. Zero is untimed.
    std::size_t gpu_pair = 0;
};

struct iris_group_cost {
    std::size_t passes = 0;
    std::size_t skipped = 0;
    std::size_t timed = 0;
    double cpu_ms = 0;
    double sampled_gpu_ms = 0;

    void add( const iris_pass_cost &pass, std::optional<double> gpu_ms ) {
        ++passes;
        skipped += pass.skipped;
        cpu_ms += pass.record_cpu_ms;
        if( gpu_ms ) {
            ++timed;
            sampled_gpu_ms += *gpu_ms;
        }
    }

    std::optional<double> gpu_ms() const {
        return passes && timed == passes ? std::optional<double>( sampled_gpu_ms ) : std::nullopt;
    }
};

// Count SDL draw calls while recording one world submission. Only accepted
// submissions publish these counters. An indirect call can issue many commands.
class gpu_queries;
class draw_probe
{
    public:
        explicit draw_probe( bool enabled ) : previous( current ) {
            current = enabled ? this : nullptr;
        }
        ~draw_probe() {
            current = previous;
        }
        draw_probe( const draw_probe & ) = delete;
        draw_probe &operator=( const draw_probe & ) = delete;

        static void direct() {
            if( current ) {
                ++current->direct_calls;
            }
        }
        static void indirect( unsigned commands ) {
            if( current ) {
                ++current->indirect_calls;
                current->indirect_commands += commands;
            }
        }

        static draw_probe *active() {
            return current;
        }
        gpu_queries *timestamps = nullptr;
        std::vector<iris_pass_cost> iris_passes;
        unsigned direct_calls = 0;
        unsigned indirect_calls = 0;
        std::uint64_t indirect_commands = 0;
    private:
        inline static thread_local draw_probe *current = nullptr;
        draw_probe *previous;
};
} // namespace fp3d_regression
#endif
