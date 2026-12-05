#pragma once
#ifndef CATA_SRC_FP3D_VRM_CACHE_H
#define CATA_SRC_FP3D_VRM_CACHE_H

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include "fp3d_mmd_model.h"
#include "fp3d_vrm_catalog.h"
#include "fp3d_vrm_model.h"
#include "fp3d_vrm_retarget.h"

namespace fp3d_mmd
{
struct motion_clip;
struct rig_description;
}

namespace fp3d_vrm
{

inline constexpr std::uint64_t cache_mib = 1024 * 1024;
inline constexpr std::uint64_t default_cache_limit = 2048 * cache_mib;
inline constexpr std::array<std::string_view, 7> cache_categories{
    "index", "models", "textures", "retargeted", "activities", "motions", "thumbnails"
};

struct cache_usage {
    std::array<std::uint64_t, cache_categories.size()> categories{};
    std::uint64_t bytes = 0;
};

enum class cache_operation { inspect, trim, clear };
cache_usage manage_disk_cache( const std::filesystem::path &cache, cache_operation operation,
                               std::uint64_t limit = default_cache_limit );

struct cached_model {
    model resource;
    bool disk_hit = false;
};

struct cached_animations {
    retargeted_animations resource;
    bool disk_hit = false;
};

struct cached_activity_bank {
    retargeted_activity_bank resource;
    bool disk_hit = false;
};

struct cached_image {
    image_rgba resource;
    bool disk_hit = false;
};

struct cached_pmx {
    fp3d_mmd::parsed_model resource;
    bool disk_hit = false;
    bool memory_hit = false;
};

cached_model load_cached_model( const std::filesystem::path &cache, std::string_view source );
std::shared_ptr<const model> load_shared_model( const std::filesystem::path &cache,
        std::string_view source, bool populate_disk = false );
cached_animations load_cached_animations( const std::filesystem::path &cache,
        const model &target, const animation_library &source );
cached_activity_bank load_cached_activities( const std::filesystem::path &cache,
        const model &target, const activity_animation_bank &source, activity_action first );
cached_image load_cached_pmx_image( const std::filesystem::path &cache, std::string_view bytes,
                                    std::string_view digest, unsigned max_edge, bool tga );
cached_pmx load_cached_pmx( const std::filesystem::path &cache, std::string_view bytes,
                           const std::string &digest, bool populate_disk = false );
fp3d_mmd::rig_description load_cached_pmx_rig( const std::filesystem::path &cache,
        const mmd::PmxModel &source, std::string_view digest, bool &disk_hit );
fp3d_mmd::mesh_topology load_cached_pmx_topology( const std::filesystem::path &cache,
        const mmd::PmxModel &source, std::string_view digest, bool &disk_hit );
fp3d_mmd::motion_clip load_cached_vmd( const std::filesystem::path &cache, std::string_view bytes,
                                      const std::string &digest );
std::string load_cached_thumbnail( const std::filesystem::path &cache,
                                   const file_io::read_file &model_file, thumbnail_range range );
std::filesystem::path game_cache_directory();
std::filesystem::path enabled_game_cache_directory();
std::uint64_t game_cache_limit();

std::optional<model_catalog::index> read_cached_index( const std::filesystem::path &cache,
        std::string_view directory_id );
void write_cached_index( const std::filesystem::path &cache, std::string_view directory_id,
                         const model_catalog::index &entries );

bool valid_cached_model( const model &resource );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_CACHE_H
