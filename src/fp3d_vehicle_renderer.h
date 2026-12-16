#pragma once
#ifndef CATA_SRC_FP3D_VEHICLE_RENDERER_H
#define CATA_SRC_FP3D_VEHICLE_RENDERER_H

#if defined(TILES) && defined(ENABLE_FP3D)
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "coordinates.h"
#include "fp3d_camera.h"

namespace fp3d_snapshot
{
struct scene_snapshot;
}

namespace fp3d_gpu_camera_math
{
struct matrix4;
}
namespace fp3d_geometry
{
struct mesh;
struct draw_range;
}
namespace fp3d_vehicle
{
enum class role : unsigned char {
    frame, wheel, door, window, roof, seat, engine, cargo, armor, body, light, other
};

// Top of the standard cabin cushion, including its upholstery layer.
inline constexpr float cabin_seat_surface = .592f;

// Entirely owned game-thread snapshot. No map, vehicle or part pointers
// survive into the rendering stage.
struct part_view {
    int index = -1;
    int mount_x = 0;
    int mount_y = 0;
    // Actual native tile of this particular mounted part; its rounded
    // occupancy is ONLY for native interaction (never for 3D geometry).
    tripoint_abs_ms native_position = tripoint_abs_ms::zero;
    std::string id;
    std::string variant;
    std::string looks_like;
    role kind = role::other;
    bool broken = false;
    bool open = false;
    bool glazed_door = false; // CDDA DOOR+WINDOW must not become a windshield
    bool hidden = false;
    float health = 1;
    // Render-only override for a moving door; negative means native state.
    float visual_open_fraction = -1.f;
    bool enabled = false; // native enabled and available; render-only work animation
};
// A rigid rotation in scene axes (east, up, south) after the vehicle yaw.
// The vertical components of the rotated east/south axes are sx and sz.
struct body_grade {
    float lift = 0.f;
    float sx = 0.f;
    float sz = 0.f;
    float cosine = 1.f;

    bool tilted() const {
        return sx != 0.f || sz != 0.f;
    }
    std::array<float, 3> rotate( float x, float y, float z, bool inverse = false ) const {
        const float rise = sx * x + sz * z;
        const float correction = rise / ( 1.f + cosine ) + ( inverse ? -y : y );
        return { x - sx * correction, cosine * y + ( inverse ? -rise : rise ), z - sz * correction };
    }
};
body_grade fit_body_grade( const std::vector<std::array<float, 3>> &supports );

struct vehicle_view {
    tripoint_abs_ms origin;
    std::string name;
    float angle_degrees = 0;
    int pivot_x = 0;
    int pivot_y = 0;
    int real_parts = 0;
    std::vector<part_view> parts; // only native-visible, non-fake parts
    int velocity_vmi = 0;
    float steering_degrees = 0.f;
    bool engine_running = false;
    std::uintptr_t render_identity = 0; // opaque runtime key, never dereferenced
    // Tile-centered renderer coordinates, relative to the native map origin.
    std::array<float, 2> root_offset{};
    bool continuous = false;
    body_grade grade;
    std::uint64_t realtime_entity_id = 0;
};

// Pure data operations are testable without GL and independently of pose.
std::uint64_t topology_signature( const vehicle_view &vehicle );
bool is_rolling_trash_can( const vehicle_view &vehicle );
namespace rolling_bin
{
constexpr float body_bottom = .14f;
constexpr float lid_width = .60f;
constexpr float lid_top = 1.025f;
constexpr float wheel_x = -.21f;
constexpr float wheel_z = .295f;
constexpr float wheel_scale = .32f;
} // namespace rolling_bin
// World-space geometry from the native-visible snapshot for the GPU migration.
struct gpu_vehicle_counts {
    unsigned wheels = 0;
    unsigned modular_parts = 0;
    unsigned connected_shells = 0;
    unsigned camera_skipped_bodies = 0;
};
struct gpu_body_bounds {
    std::array<float, 3> min;
    std::array<float, 3> max;
};
struct gpu_body_visibility {
    struct entry {
        vehicle_view source;
        tripoint_abs_ms scene_origin;
        gpu_body_bounds bounds;
        unsigned atlas_revision;
        double wheel_distance;
        float steering;
        float rotor;
        std::uint64_t last_frame;
    };
    std::unordered_map<std::uintptr_t, entry> entries;
    std::uint64_t frame = 0;
    using visibility_test = std::function<bool( const gpu_body_bounds & )>;
};
struct gpu_vehicle_draw_group {
    std::size_t first_range;
    tripoint_abs_ms origin;
    bool rail_vehicle = false;
};
gpu_vehicle_counts append_gpu_vehicle_geometry( const fp3d_snapshot::scene_snapshot &scene,
                            const fp3d_camera::pose &pose,
                            const fp3d_gpu_camera_math::matrix4 &projection, int width, int height,
                            fp3d_geometry::mesh &mesh,
                            std::vector<fp3d_geometry::draw_range> &ranges,
                            const tripoint_abs_ms *highlighted_cargo = nullptr,
                            std::vector<gpu_vehicle_draw_group> *groups = nullptr,
                            std::uint64_t animation_ms = 0,
                            const fp3d_camera::offset *rider_visual = nullptr,
                            gpu_body_visibility *camera_visibility = nullptr,
                            const gpu_body_visibility::visibility_test &body_hidden = {} );
unsigned append_gpu_vehicle_glass( const fp3d_snapshot::scene_snapshot &scene,
                                   const fp3d_camera::frustum &view, fp3d_camera::offset camera,
                                   fp3d_geometry::mesh &mesh,
                                   std::vector<fp3d_geometry::draw_range> &ranges,
                                   const std::array<float, 4> *clear_tint = nullptr,
                                   std::vector<gpu_vehicle_draw_group> *groups = nullptr,
                                   std::uint64_t animation_ms = 0,
                                   const fp3d_camera::offset *rider_visual = nullptr );
void release(); // called before GL context or material atlas is destroyed
void draw( const fp3d_snapshot::scene_snapshot &scene,
           const fp3d_camera::frustum &view, fp3d_camera::offset camera );
// Draw exactly the opaque mesh used by the vehicle pass into a depth-only
// sunlight FBO. Shadow callers must set up their projection and color mask.
// Deliberately excludes separately alpha-blended window panes.
void draw_shadow( const fp3d_snapshot::scene_snapshot &scene, float radius );
// Real alpha-blended windows, drawn after opaque geometry and actors.
void draw_glass( const fp3d_snapshot::scene_snapshot &scene,
                 const fp3d_camera::frustum &view, fp3d_camera::offset camera );
} // namespace fp3d_vehicle
#endif
#endif
