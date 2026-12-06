#pragma once
#ifndef CATA_SRC_FP3D_GPU_PAGE_REVISION_H
#define CATA_SRC_FP3D_GPU_PAGE_REVISION_H

#include <cstdint>
#include <memory>
#include <vector>

namespace fp3d_gpu
{
// Stamps are comparable only within the same arena and are immutable once
// attached to a prepared frame.
struct instance_page_revision {
    std::shared_ptr<const void> arena;
    std::vector<std::uint64_t> pages;
};
} // namespace fp3d_gpu

#endif // CATA_SRC_FP3D_GPU_PAGE_REVISION_H
