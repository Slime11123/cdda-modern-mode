#pragma once
#ifndef CATA_SRC_FP3D_IRIS_RENDER_GRAPH_H
#define CATA_SRC_FP3D_IRIS_RENDER_GRAPH_H

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace fp3d_iris
{
enum class pass_kind { fullscreen, compute, geometry };

struct graph_viewport {
    float scale;
    float x;
    float y;
};

struct graph_pass {
    std::string program;
    std::vector<std::string> reads;
    // Each write names a new logical version. A pass can sample the previous
    // version of an attachment while writing its next version.
    std::vector<std::string> writes;
    std::string depth_write{};
    pass_kind kind = pass_kind::fullscreen;
    // Destination color version -> previous contents to load before drawing.
    std::map<std::string, std::string> color_loads{};
    std::optional<graph_viewport> viewport{};
    // Inherit an earlier depth image before writing this stage's depth version.
    std::string depth_load{};
    std::vector<std::string> vertex_reads{};
    // Color version retained for native draws immediately around this pass.
    std::string native_color{};
    // Logical sampler aliases which borrow a snapshot of a different buffer.
    std::map<std::string, std::string> sampler_aliases{};
    // These compute outputs are initialized from their color load and then
    // bound to one storage slot for both imageLoad and imageStore.
    std::set<std::string> read_write_images{};
    bool writes_storage_buffers = false;
    std::set<std::string> mipmapped_inputs{};
    std::string native_opaque_depth{};
};

// Returns a previous version used only to load an attachment, never sampled
// or observed by a native callback in the same pass.
inline const std::string *attachment_load_only( const graph_pass &pass, const std::string &output ) {
    if( pass.kind == pass_kind::compute || pass.program == "gbuffers_water" ) {
        return nullptr;
    }
    const std::string *source = nullptr;
    if( output == pass.depth_write && !pass.depth_load.empty() ) {
        source = &pass.depth_load;
    } else if( const auto it = pass.color_loads.find( output ); it != pass.color_loads.end() ) {
        source = &it->second;
    }
    if( !source || pass.native_color == *source || pass.native_opaque_depth == *source ) {
        return nullptr;
    }
    const auto contains = [&]( const auto &names ) {
        return std::find( names.begin(), names.end(), *source ) != names.end();
    };
    if( contains( pass.reads ) || contains( pass.vertex_reads ) ||
        pass.mipmapped_inputs.count( *source ) ||
        std::any_of( pass.sampler_aliases.begin(), pass.sampler_aliases.end(),
    [&]( const auto &entry ) { return entry.first == *source || entry.second == *source; } ) ) {
        return nullptr;
    }
    // A source cannot back two outputs of the same draw.
    const auto copies = std::count_if( pass.color_loads.begin(), pass.color_loads.end(),
    [&]( const auto &entry ) { return entry.second == *source; } );
    if( copies + ( pass.depth_load == *source ) != 1 ) {
        return nullptr;
    }
    return source;
}

inline std::vector<std::string> graph_outputs( const graph_pass &pass )
{
    auto result = pass.writes;
    if( !pass.depth_write.empty() ) {
        result.push_back( pass.depth_write );
    }
    return result;
}

struct graph_validation {
    std::string error;
    // The last pass that uses each image. Frame outputs remain live through
    // presentation, which follows the last pass.
    std::map<std::string, size_t> last_use;
};

inline graph_validation validate_graph( const std::vector<std::string> &external,
                                        const std::vector<graph_pass> &passes,
                                        const std::string &frame_output )
{
    std::set<std::string> images;
    std::set<std::string> programs;
    graph_validation result;
    for( const auto &image : external ) {
        if( image.empty() || !images.insert( image ).second ) {
            return { "Invalid external image: " + image, {} };
        }
    }
    for( size_t index = 0; index < passes.size(); ++index ) {
        const auto &pass = passes[index];
        if( pass.program.empty() || !programs.insert( pass.program ).second ) {
            return { "Invalid program: " + pass.program, {} };
        }
        if( pass.kind == pass_kind::compute && !pass.vertex_reads.empty() ) {
            return { pass.program + " has vertex inputs on a compute stage", {} };
        }
        for( const auto *reads : { &pass.reads, &pass.vertex_reads } ) {
            for( const auto &image : *reads ) {
                if( images.count( image ) == 0 ) {
                    return { pass.program + " reads unavailable image: " + image, {} };
                }
                result.last_use[image] = index;
            }
        }
        if( !pass.native_color.empty() ) {
            if( images.count( pass.native_color ) == 0 ) {
                return { pass.program + " needs unavailable native color: " + pass.native_color, {} };
            }
            result.last_use[pass.native_color] = index;
        }
        if( !pass.native_opaque_depth.empty() ) {
            if( pass.native_color.empty() || !images.count( pass.native_opaque_depth ) ) {
                return { pass.program + " needs unavailable native opaque depth", {} };
            }
            result.last_use[pass.native_opaque_depth] = index;
        }
        for( const auto &[destination, source] : pass.color_loads ) {
            if( std::find( pass.writes.begin(), pass.writes.end(), destination ) == pass.writes.end() ||
                images.count( source ) == 0 ) {
                return { pass.program + " has invalid color load: " + destination + " from " + source, {} };
            }
            result.last_use[source] = index;
        }
        for( const auto &image : pass.read_write_images ) {
            if( pass.kind != pass_kind::compute || !pass.color_loads.count( image ) ) {
                return { pass.program + " has uninitialized read/write storage image: " + image, {} };
            }
        }
        if( !pass.depth_load.empty() ) {
            if( pass.kind == pass_kind::compute || pass.depth_write.empty() ||
                !images.count( pass.depth_load ) ) {
                return { pass.program + " has invalid depth load: " + pass.depth_load, {} };
            }
            result.last_use[pass.depth_load] = index;
        }
        for( const auto &image : graph_outputs( pass ) ) {
            if( image.empty() || !images.insert( image ).second ) {
                return { pass.program + " overwrites an existing image version: " + image, {} };
            }
            result.last_use[image] = index;
        }
    }
    if( images.count( frame_output ) == 0 ) {
        return { "Unavailable frame output: " + frame_output, {} };
    }
    result.last_use[frame_output] = passes.size();
    return result;
}
} // namespace fp3d_iris

#endif
