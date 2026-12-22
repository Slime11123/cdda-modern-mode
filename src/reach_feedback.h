#pragma once

#include <cstdint>

namespace modern_reach
{
enum class cue : unsigned char { off, empty, ready, distant, blocked };

struct feedback {
    cue status = cue::off;
    std::uint64_t strike = 0;
};

// Only the local viewport writes this. The simulation stores feedback per player.
inline cue reticle = cue::off;
inline bool active()
{
    return reticle != cue::off;
}
} // namespace modern_reach
