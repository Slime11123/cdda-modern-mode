#pragma once
#ifndef CATA_SRC_FP3D_TRACE_OFFSETS_H
#define CATA_SRC_FP3D_TRACE_OFFSETS_H

#include <array>

namespace fp3d_projectile_fx
{
// Positions at the instant of the shot, relative to each endpoint tile's
// centre. A miss or a fog-clipped endpoint stays at its tile centre.
struct trace_offsets {
    using offset = std::array<float, 2>;
    offset start{};
    offset end{};

    trace_offsets clipped( bool keep_start, bool keep_end ) const {
        return { keep_start ? start : offset{}, keep_end ? end : offset{} };
    }
};
} // namespace fp3d_projectile_fx

#endif // CATA_SRC_FP3D_TRACE_OFFSETS_H
