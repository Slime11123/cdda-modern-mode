#pragma once
#ifndef CATA_SRC_FP3D_VRM_LOADER_H
#define CATA_SRC_FP3D_VRM_LOADER_H

#include <string>
#include <string_view>
#include <vector>

#include "fp3d_vrm_model.h"

namespace fp3d_vrm
{

// Loads an in-memory VRM, with no filesystem or network resource resolver.
model load_model( std::string_view bytes );

// Embedded PNG/JPEG only. The batch fits all images within the decoded-byte budget.
image_rgba decode_model_image( std::string_view bytes, std::size_t budget );
std::vector<image_rgba> decode_model_images( const std::vector<std::string_view> &images,
        std::size_t budget );
image_rgba decode_pmx_image( std::string_view bytes, unsigned max_edge, bool tga );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_LOADER_H
