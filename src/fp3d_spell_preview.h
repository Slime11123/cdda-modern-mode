#pragma once
#ifndef CATA_SRC_FP3D_SPELL_PREVIEW_H
#define CATA_SRC_FP3D_SPELL_PREVIEW_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "coordinates.h"
#include "map_scale_constants.h"

class avatar;
class spell;
namespace fp3d_compositor
{
// Unproject coordinates only. This must not query unseen geometry or actors.
std::optional<tripoint_abs_ms> spell_floor_target( int range );
}
namespace fp3d_spell_mode
{
struct entry;
}
namespace fp3d_multiplayer
{
struct peer_view;
struct spell_aim_result {
    bool self = false;
    bool valid = false;
    std::uint64_t entity = 0;
};
spell_aim_result resolve_spell_aim( const peer_view &view, const fp3d_spell_mode::entry &selected,
                                    const std::optional<tripoint_abs_ms> &pos, std::uint64_t entity );
} // namespace fp3d_multiplayer

namespace fp3d_spell_mode
{
// A missing cursor hit is valid for automatic spells.
bool begin_pointer_spell( avatar &who, const std::string &name,
                          const std::optional<tripoint_bub_ms> &pointer );

struct preview {
    tripoint_abs_ms target;
    bool valid = false;
    bool variable = false;
    std::vector<tripoint_abs_ms> area;
    // Outside the damage cone, a pressure wave can still displace objects.
    std::vector<tripoint_abs_ms> wave = {};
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
