#pragma once
#ifndef CATA_SRC_FP3D_IRIS_BLOCK_LIGHT_H
#define CATA_SRC_FP3D_IRIS_BLOCK_LIGHT_H
#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include "coordinates.h"

class map;

namespace fp3d_snapshot
{
struct scene_snapshot;
}

namespace fp3d_iris
{
inline constexpr int max_block_light = 15;
inline constexpr int glass_light_loss = 2;

enum class light_face : std::uint8_t {
    east = 1, west = 2, south = 4, north = 8, up = 16, down = 32
};

struct block_light_cell {
    std::uint8_t open_faces = 0;
    // Cost to enter through an open face, including the one-level distance loss.
    std::uint8_t attenuation = 1;
    bool glass_above = false;
    bool glass_floor = false;

    bool operator==( const block_light_cell &other ) const {
        return open_faces == other.open_faces && attenuation == other.attenuation &&
               glass_above == other.glass_above && glass_floor == other.glass_floor;
    }

    bool passes( light_face face ) const {
        return ( open_faces & static_cast<std::uint8_t>( face ) ) != 0;
    }
};

struct block_light_source {
    tripoint_abs_ms position;
    int level = 0;

    bool operator==( const block_light_source &other ) const {
        return position == other.position && level == other.level;
    }
};

using block_light_topology = std::unordered_map<tripoint_abs_ms, block_light_cell>;
using block_light_levels = std::unordered_map<tripoint_abs_ms, std::uint8_t>;

int light_level_at( const block_light_levels &levels, const tripoint_abs_ms &position );
std::array<int, 2> eye_brightness_at( const tripoint_abs_ms &position,
                                     const block_light_levels &block, const block_light_levels &sky );

// The input contains only cells with known render topology. Unlisted cells do
// not propagate or expose light. Sky light and native brightness are separate.
block_light_levels propagate_block_light( const block_light_topology &topology,
        const std::vector<block_light_source> &sources );

// Project already captured native emitters onto the compatibility scale.
// The caller supplies the native intensity corresponding to level 15.
block_light_levels scene_block_light( const fp3d_snapshot::scene_snapshot &scene,
                                      float full_level_emission,
                                      const block_light_topology &receiver_air = {} );
// Exposures must come from native visibility/topology. They are not inferred
// from the absence of a ceiling in a partial snapshot.
block_light_levels scene_sky_light( const fp3d_snapshot::scene_snapshot &scene,
                                    const std::vector<block_light_source> &exposed,
                                    const block_light_topology &receiver_air = {} );
// Call on the game thread after capture and after the native caches are ready.
// Empty space deliberately omitted by mesh capture can still receive and
// transmit light around a visible upper floor. These cells never make geometry.
struct sky_sampling_stats {
    std::size_t reused_roof_pages = 0;
    std::size_t rebuilt_roof_pages = 0;
    std::size_t reused_air_samples = 0;
    std::size_t rebuilt_air_samples = 0;
};

struct scene_sky_inputs {
    block_light_topology receiver_air;
    std::vector<block_light_source> exposed;
    bool reused = false;
};

class sky_sampling_cache
{
    public:
        sky_sampling_cache();
        ~sky_sampling_cache();
        void reset();
        void begin_frame( const map &here );
        // Starts a new sampling frame and validates native inputs before reuse.
        const scene_sky_inputs &sample_scene( const fp3d_snapshot::scene_snapshot &scene, const map &here );
        bool active_for( const map &here ) const;
        const sky_sampling_stats &stats() const;
        int sky_at( const tripoint_bub_ms &p );
        std::optional<block_light_cell> receiver_at( const tripoint_bub_ms &p );

    private:
        struct impl;
        std::unique_ptr<impl> data_;
};

block_light_topology capture_receiver_air( const fp3d_snapshot::scene_snapshot &scene, const map &here,
        sky_sampling_cache *cache = nullptr );
std::vector<block_light_source> capture_sky_exposure( const fp3d_snapshot::scene_snapshot &scene,
        const map &here, const block_light_topology &receiver_air = {},
        sky_sampling_cache *cache = nullptr );
block_light_levels scene_sky_light( const fp3d_snapshot::scene_snapshot &scene, const map &here,
                                    const block_light_topology &receiver_air = {} );
struct scene_light_levels {
    block_light_levels block;
    block_light_levels sky;
};
// Render-only light for closed shutters and curtains. Never feed these
// values back into the propagation solver.
class shutter_light_cache
{
    public:
        void rebuild( const fp3d_snapshot::scene_snapshot &scene );
        // Returns true when a previously packed light volume needs refreshing.
        bool update( const scene_light_levels &lights, const tripoint_abs_ms &viewer,
                     bool lights_changed );
        const std::optional<scene_light_levels> &levels() const {
            return levels_;
        }
    private:
        struct receiver {
            tripoint_abs_ms position;
            bool along_x;
            bool along_y;
        };
        std::vector<receiver> receivers_;
        std::optional<scene_light_levels> levels_;
        bool rebuilt_ = false;
};

std::optional<scene_light_levels> shutter_surface_lights( const fp3d_snapshot::scene_snapshot &scene,
        const scene_light_levels &lights, const tripoint_abs_ms &viewer );
scene_light_levels propagate_scene_lights( const fp3d_snapshot::scene_snapshot &scene,
        float full_level_emission, const block_light_topology &receiver_air,
        const std::vector<block_light_source> &exposed );

struct scene_light_update {
    bool rebuilt = true;
    bool topology_patched = false;
    bool topology_reused = false;
    bool block_inputs_reused = false;
    bool sky_inputs_reused = false;
    bool block_changed = false;
    bool sky_changed = false;
    std::size_t changed_inputs = 0;
    std::size_t visited = 0;
};

class scene_light_cache
{
    public:
        // Inputs and retained outputs are in world coordinates, never camera-relative.
        const scene_light_levels &update( const fp3d_snapshot::scene_snapshot &scene,
                                         float full_level_emission,
                                         const block_light_topology &receiver_air,
                                         const std::vector<block_light_source> &exposed );
        const scene_light_levels &lights() const {
            return lights_;
        }
        const scene_light_update &last_update() const {
            return last_update_;
        }

    private:
        bool ready_ = false;
        bool unique_positions_ = false;
        bool direct_sky_seeds_ = false;
        unsigned geometry_generation_ = 0;
        block_light_topology receiver_air_;
        std::vector<block_light_source> block_inputs_;
        std::vector<block_light_source> sky_inputs_;
        block_light_topology topology_;
        block_light_levels block_sources_;
        block_light_levels sky_sources_;
        block_light_levels exposed_;
        scene_light_levels lights_;
        scene_light_update last_update_;
};

struct light_volume_bounds {
    tripoint_abs_ms origin;
    std::array<std::uint32_t, 3> extent{};
};

// Words are ordered east, south, then storey. Block light uses bits 0–3 and
// sky light uses bits 4–7. Values outside the bounds are omitted.
std::optional<std::vector<std::uint32_t>> pack_light_volume( const light_volume_bounds &bounds,
        const block_light_levels &block, const block_light_levels &sky );
} // namespace fp3d_iris
#endif
#endif
