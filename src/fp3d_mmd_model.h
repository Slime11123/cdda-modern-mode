#pragma once
#ifndef CATA_SRC_FP3D_MMD_MODEL_H
#define CATA_SRC_FP3D_MMD_MODEL_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mmd
{
struct PmxModel;
}
namespace fp3d_player_model
{
struct model;
}

namespace fp3d_mmd
{
inline constexpr std::size_t pmx_file_limit = 64 * 1024 * 1024;
inline constexpr std::size_t pmx_metadata_limit = 1024 * 1024;

struct metadata {
    bool pmx21 = false;
    std::string name;
};

struct parsed_model {
    std::shared_ptr<const mmd::PmxModel> pmx;
    metadata info;
    std::vector<std::string> texture_paths;
    std::size_t vertices = 0;
    std::size_t bones = 0;
    std::size_t morphs = 0;
};

struct draw_topology {
    std::vector<std::uint32_t> source_vertices;
    std::vector<std::uint32_t> indices;
};

using mesh_topology = std::vector<draw_topology>;

metadata probe( std::string_view bytes );
parsed_model parse( std::string_view bytes );
parsed_model describe_model( std::shared_ptr<const mmd::PmxModel> source );
bool valid_cached_pmx( const mmd::PmxModel &source, std::string_view bytes );
mesh_topology build_mesh_topology( const mmd::PmxModel &source );
bool valid_mesh_topology( const mmd::PmxModel &source, const mesh_topology &topology );
void build_render_mesh( fp3d_player_model::model &resource, mesh_topology topology );
} // namespace fp3d_mmd

#endif // CATA_SRC_FP3D_MMD_MODEL_H
