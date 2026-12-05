#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_MODEL_LOADER_H
#define CATA_SRC_FP3D_PLAYER_MODEL_LOADER_H

#include <stdexcept>

#include "fp3d_vrm_cache.h"

namespace fp3d_player_model
{
using fp3d_vrm::game_model_directory;
using fp3d_vrm::model_catalog;

std::shared_ptr<const model> load_pmx_model( const model_catalog &catalog, const std::string &selection,
        const std::filesystem::path &cache = {}, bool populate_disk = false );

inline std::shared_ptr<const model> load_selected_model( model_catalog &catalog,
        const std::string &selection, const std::filesystem::path &cache, bool populate_disk = false )
{
    catalog.refresh();
    const auto found = catalog.entries().find( selection );
    if( found == catalog.entries().end() ) {
        throw std::runtime_error( catalog.error().empty() ? "Selected player model is missing" :
                                  catalog.error() );
    }
    if( !found->second.error.empty() ) {
        throw std::runtime_error( found->second.error );
    }
    switch( found->second.format ) {
        case format_version::vrm0:
        case format_version::vrm1:
            return fp3d_vrm::load_shared_model( cache, catalog.read_model( selection ), populate_disk );
        case format_version::pmx20:
        case format_version::pmx21:
            return load_pmx_model( catalog, selection, cache, populate_disk );
        case format_version::unknown:
            break;
    }
    throw std::runtime_error( "Unsupported player model format" );
}
} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_MODEL_LOADER_H
