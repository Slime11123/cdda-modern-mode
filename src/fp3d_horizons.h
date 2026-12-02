#pragma once
#ifndef CATA_SRC_FP3D_HORIZONS_H
#define CATA_SRC_FP3D_HORIZONS_H

#include <memory>
#include <cstdint>
#include <string>
#include <vector>

#include "coordinates.h"

namespace fp3d_horizons
{
enum class mode { off, legacy, advanced };
mode selected_mode();

enum class surface { ground, water_shallow, water_deep, building, canopy, tower };
enum class source { overmap, mapgen, special, saved, loaded };

struct patch {
    tripoint_abs_ms position;
    int width;
    int depth;
    surface type;
    source provenance;
    std::string material;
    std::string roof;
    float height = 0;
    unsigned hidden_sides = 0;
};

struct region {
    tripoint_abs_ms position;
    int side;
    int lod;
    float height;
    std::uint64_t version;
    bool cached = false;
    std::vector<patch> patches;
};

// Owned by the live compositor. Worker jobs only receive value data.
class manager
{
    public:
        manager();
        ~manager();
        void clear();
        void invalidate( const tripoint_abs_ms &position );
        bool update( const tripoint_abs_ms &origin, float eye_x, float eye_y,
                     float yaw, float eye_height, int viewport_height, int distance, int quality,
                     int budget, bool persistent );
        const std::vector<std::shared_ptr<const region>> &visible() const;

    private:
        struct state;
        struct scheduler;
        std::unique_ptr<state> state_;
        std::unique_ptr<scheduler> scheduler_;
};
} // namespace fp3d_horizons

#endif // CATA_SRC_FP3D_HORIZONS_H
