#pragma once
#ifndef CATA_SRC_FP3D_NEARBY_H
#define CATA_SRC_FP3D_NEARBY_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cata_imgui.h"
#include "coordinates.h"

namespace fp3d_nearby
{
struct location {
    tripoint delta;
    std::optional<point> pixel;
};

location local_position( const tripoint_bub_ms &target,
                         std::array<double, 2> fraction = { .5, .5 } );
extern thread_local std::optional<location> selection;

// Shared by the native list mirror and the real-time observer.
struct layout {
    float x;
    float width;
};
layout sidebar( float screen, float font, const location *target );
void mark( const location &target, layout dock );

struct entry {
    std::uint64_t id;
    std::string name;
    location position;
    int hp;
    int maximum;
    std::string attitude;
};

class live_list final : public cataimgui::window
{
    public:
        live_list();
        void update( std::vector<entry> rows );
        void draw() override;
    private:
        void draw_controls() override;
        std::vector<entry> rows;
        int index = 0;
        bool reveal = true;
};
}
#endif
#endif
