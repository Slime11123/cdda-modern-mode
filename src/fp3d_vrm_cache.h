#pragma once
#ifndef CATA_SRC_FP3D_VRM_CACHE_H
#define CATA_SRC_FP3D_VRM_CACHE_H

#include <filesystem>
#include <optional>
#include <string_view>

#include "fp3d_vrm_catalog.h"
#include "fp3d_vrm_model.h"
#include "fp3d_vrm_retarget.h"

namespace fp3d_vrm
{

struct cached_model {
    model resource;
    bool disk_hit = false;
};

struct cached_animations {
    retargeted_animations resource;
    bool disk_hit = false;
};

cached_model load_cached_model( const std::filesystem::path &cache, std::string_view source );
std::shared_ptr<const model> load_shared_model( const std::filesystem::path &cache,
        std::string_view source );
cached_animations load_cached_animations( const std::filesystem::path &cache,
        const model &target, const animation_library &source );
std::filesystem::path game_cache_directory();

std::optional<model_catalog::index> read_cached_index( const std::filesystem::path &cache,
        std::string_view directory_id );
void write_cached_index( const std::filesystem::path &cache, std::string_view directory_id,
                         const model_catalog::index &entries );

bool valid_cached_model( const model &resource );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_CACHE_H
