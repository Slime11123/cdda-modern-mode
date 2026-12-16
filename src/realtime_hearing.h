#pragma once

#include <cstdint>
#include "sounds.h"

namespace sounds
{
// Call with the listener's map active. Only the perceived location leaves the host.
std::vector<realtime_sound_marker> get_realtime_markers( const Character &listener );
void forget_listener( const Character &listener );
void character_footstep( const Character &source, int volume, const std::string &description,
                         bool ambient );

struct heard_effect {
    std::string id;
    std::string variant;
    std::string season;
    bool indoors;
    bool night;
    int volume;
    int bearing; // -1 for non-directional sounds
    void play() const;
};

std::vector<heard_effect> pending_effects( const Character &listener );
void consume_effects( const Character &listener, size_t count );
}
