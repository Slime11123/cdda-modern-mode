#pragma once
#ifndef CATA_SRC_FP3D_VEGETATION_H
#define CATA_SRC_FP3D_VEGETATION_H

#include <cstdint>
#include <string>

#include "coordinates.h"

struct map_data_common_t;

namespace fp3d_vegetation
{
struct pose {
    float bend = 0.f;
    float base = .18f;
    bool ground_cover = false;
    bool tree = false;
    bool animated = false; // Keep redrawing through the upright frame.
};

// One clock per view. Only the weather is shared over the network.
class wind
{
    public:
        void update( uint64_t now, int mph, bool visible );
        bool active() const {
            return strength > 0.f;
        }
        pose sample( const map_data_common_t &plant, const std::string &id, point_abs_ms pos ) const;

    private:
        uint64_t last = 0;
        double phase = 0;
        float strength = 0.f;
};
} // namespace fp3d_vegetation

#endif // CATA_SRC_FP3D_VEGETATION_H
