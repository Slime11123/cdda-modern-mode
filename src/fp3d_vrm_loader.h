#pragma once
#ifndef CATA_SRC_FP3D_VRM_LOADER_H
#define CATA_SRC_FP3D_VRM_LOADER_H

#include <string>
#include <string_view>

#include "fp3d_vrm_model.h"

namespace fp3d_vrm
{

// Loads an in-memory VRM, with no filesystem or network resource resolver.
model load_model( std::string_view bytes );

// Embedded PNG/JPEG only. The caller supplies its remaining decoded-byte budget.
image_rgba decode_model_image( std::string_view bytes, std::size_t budget );

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_LOADER_H
