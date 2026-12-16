#pragma once
#ifndef CATA_SRC_FP3D_HORIZONS_H
#define CATA_SRC_FP3D_HORIZONS_H

#include <array>
#include <memory>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "coordinates.h"
#include "cuboid_rectangle.h"

namespace fp3d_horizons
{
enum class mode { off, legacy, advanced };
mode selected_mode();

enum class surface { ground, water_shallow, water_deep, building, canopy, tower };
enum class source { overmap, mapgen, special, saved, loaded };

struct road_piece {
    point begin;
    point end;
    bool paved;
};

// Partition one overmap tile. Connectivity bits run clockwise from north.
std::array<road_piece, 9> road_partition( int half_width, unsigned connections );

inline constexpr int canopy_stride = 8;
inline constexpr int first_canopy_coordinate( int position )
{
    constexpr int phase = 3;
    return position + ( phase - position % canopy_stride + canopy_stride ) % canopy_stride;
}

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

// Return non-overlapping pieces outside the captured near terrain footprint.
std::array<half_open_rectangle<point_abs_ms>, 4> clip_to_distant_terrain(
    const patch &part, const half_open_rectangle<point_abs_ms> &near );

struct region {
    tripoint_abs_ms position;
    int side;
    int lod;
    float height;
    std::uint64_t version;
    bool cached = false;
    std::vector<patch> patches;
    // First occurrences, in atlas request order. Built for disk hits too.
    std::vector<size_t> material_patches;
    size_t bytes = 0;
};

struct lod_transition;
std::shared_ptr<const lod_transition> plan_lod_transition( std::shared_ptr<const region> previous,
        const region &next );

struct visible_region {
    std::shared_ptr<const region> data;
    std::shared_ptr<const lod_transition> transition;
    unsigned step = 0;

    const region *previous() const;
    bool includes( const patch &part, bool previous_mesh ) const;
};

// Owned by the live compositor. Worker jobs only receive value data.
class manager
{
    public:
        manager();
        ~manager();
        void clear();
        void invalidate( const tripoint_abs_ms &position );
        bool update( const tripoint_abs_ms &origin,
                     const std::optional<half_open_rectangle<point_abs_ms>> &near_terrain,
                     float eye_x, float eye_y, float yaw, float eye_height, int viewport_height,
                     int distance, int quality, int budget, bool lod_hysteresis, bool animate_lod,
                     bool persistent, bool foreground_busy = false );
        const std::vector<visible_region> &visible() const;

    private:
        struct state;
        struct scheduler;
        std::unique_ptr<state> state_;
        std::unique_ptr<scheduler> scheduler_;
};
} // namespace fp3d_horizons

#endif // CATA_SRC_FP3D_HORIZONS_H
