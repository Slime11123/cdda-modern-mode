#pragma once
#ifndef CATA_SRC_FP3D_SPELL_PREVIEW_H
#define CATA_SRC_FP3D_SPELL_PREVIEW_H

#include <optional>
#include <string>
#include <vector>

#include "coordinates.h"
#include "map_scale_constants.h"

class avatar;
class spell;

namespace fp3d_spell_mode
{
struct preview {
    tripoint_abs_ms target;
    bool valid = false;
    bool variable = false;
    std::vector<tripoint_abs_ms> area;
};

// Local presentation only. The host computes a separate result per requester.
inline std::optional<preview> overlay;
// A radius-50 spell can fill more than 10,000 squares. Bound the result by
// the full sight window, not the size of a typical combat effect.
constexpr size_t max_preview_tiles = ( MAX_VIEW_DISTANCE * 2 + 1 ) * ( MAX_VIEW_DISTANCE * 2 + 1 );
preview footprint( avatar &caster, const spell &sp, const tripoint_abs_ms &target,
                   const std::string &source_type = {} );
} // namespace fp3d_spell_mode
#endif
