#pragma once
#ifndef CATA_SRC_FP3D_CAMERA_H
#define CATA_SRC_FP3D_CAMERA_H

#include "coordinates.h"
#include <array>
#include <functional>
#include <optional>
#include "map_scale_constants.h"

namespace fp3d_camera
{
constexpr float horizontal_fov_degrees = 120;
constexpr float floor_height = 2.2f;
constexpr float eye_height = 1.6f;
// Preserve enough depth precision for nearby floors after z-level changes.
// The 3D FBO uses a 24-bit depth buffer and draws distant landscape silhouettes.
constexpr float near_clip = .20f;
constexpr float far_clip = 1536.0f;
float horizontal_tangent();

// Camera-space bounds for rendering only; this never determines perception.
class frustum
{
    public:
        frustum( float yaw, float pitch, float aspect, float far_distance = far_clip );
        bool contains( float x, float y, float z, float radius ) const;
        // all_candidates means every cell passes the sphere test, not that
        // all geometry lies inside the view or is visible to the character.
        enum class cell_group { outside, partial, all_candidates };
        // Maximum change in each clip inequality over a square of cell
        // centres on one storey. Recompute once when the view changes.
        struct level_bounds {
            float depth;
            float left;
            float right;
            float lower;
            float upper;
        };
        level_bounds project_level( float half_width ) const;
        cell_group classify_cells( float x, float y, float z, const level_bounds &bounds,
                                   float minimum_radius, float maximum_radius ) const;
        bool intersects_shadow( float x, float y, float z, float radius,
                                const std::array<float, 3> &toward_light,
                                std::optional<float> receiver_floor = std::nullopt ) const;
        float right_x() const {
            return cos_yaw;
        }
        float right_z() const {
            return sin_yaw;
        }
        float up_x() const {
            return sin_pitch * sin_yaw;
        }
        float up_y() const {
            return cos_pitch;
        }
        float up_z() const {
            return -sin_pitch * cos_yaw;
        }
    private:
        bool accepts( float side, float up, float depth, float radius ) const;
        float cos_yaw;
        float sin_yaw;
        float cos_pitch;
        float sin_pitch;
        float far_distance;
        float tan_horizontal;
        float tan_vertical;
        float horizontal_margin;
        float vertical_margin;
};

// Forward/right components are camera-relative. The result is a native grid step.
tripoint_rel_ms movement( float yaw, int forward, int right );

struct offset {
    float x = 0;
    float y = 0;
    float height = eye_height; // camera and reticle must have the same eye
};

// The 3D overhead ("god view") camera. Presentation only: the raised eye never
// becomes a perception source, so this code never reads or changes the native
// visibility/lighting caches. Rotation and zoom must not reveal anything the
// avatar's own native 2D perception does not already know.
// The downward angle is fixed in the first version; middle-drag only turns the
// azimuth and the wheel only changes the distance.
constexpr float orbit_elevation_degrees = 60;
constexpr float orbit_min_distance = 1.5f;
constexpr float orbit_close_distance = 6.f;
constexpr float orbit_max_distance = 48;
constexpr float orbit_default_distance = 18;

// Orbit distance increases when zooming out. Smoothstep keeps the
// opacity derivative continuous at both ends of the transition.
float open_structure_opacity( float orbit_distance );
// Keep normal zoom speed and use finer steps for close character inspection.
float zoom_orbit_distance( float distance, float wheel_steps );
// The normal pivot is the avatar's tile. Close zoom raises it gradually to
// keep the character in frame without changing the camera's azimuth.
constexpr float orbit_pivot_height = 0;
float orbit_focus_height( float distance );

struct orbit {
    float azimuth = 0;                          // degrees; 0 looks north
    float elevation = orbit_elevation_degrees;  // degrees below the horizon
    float distance = orbit_default_distance;    // tiles from eye to pivot
};

// One camera pose for the world FBO, the pointer ray and the reticle.
// pitch follows the engine convention: positive looks down.
struct pose {
    float yaw = 0;
    float pitch = 0;
    offset eye;
};

enum class view_mode { first_person, overhead, third_person };
constexpr view_mode next_view_mode( view_mode mode )
{
    switch( mode ) {
        case view_mode::first_person: return view_mode::overhead;
        case view_mode::overhead: return view_mode::third_person;
        case view_mode::third_person: return view_mode::first_person;
    }
    return view_mode::first_person;
}
constexpr float third_min_distance = .65f;
constexpr float third_default_distance = 3.2f;
constexpr float third_max_distance = 6.f;
float close_avatar_opacity( float eye_distance );
float zoom_third_person_distance( float distance, float wheel_steps );
pose third_person_pose( const offset &anchor, float yaw, float pitch, float distance );
pose third_person_shoulder_pose( const offset &anchor, float yaw, float pitch, float distance,
                                 float aim_blend );
// Sweep the boom from the avatar to the desired camera eye.
offset clip_camera_eye( const offset &anchor, const offset &desired,
                        const std::function<bool( const offset & )> &blocked );
offset keep_first_person_wall_clearance( const offset &anchor, const offset &desired,
        const std::function<bool( int, int )> &solid_wall );
pose third_person_aim_pose( const pose &view, const offset &anchor );

// Presentation only. Retarget from the currently displayed pose on another F6.
class view_transition
{
    public:
        static constexpr unsigned duration = 600;
        void start( const pose &from, unsigned now );
        bool active( unsigned now ) const;
        pose sample( const pose &target, unsigned now, float origin_x = 0,
                     float origin_y = 0 ) const;
        void reset();
    private:
        pose source;
        unsigned started = 0;
        bool running = false;
};

// Eye = pivot - forward * distance with the same forward convention as the
// first-person camera and fp3d_targeting::ray:
// ( cos(pitch) * sin(yaw), -sin(pitch), -cos(pitch) * cos(yaw) ).
// Horizontal coordinates use one renderer unit per tile; the vertical axis uses
// the same unit (floor_height per storey). Pivot is scene-relative, so the
// caller keeps using confirmed avatar positions.
pose orbit_pose( const orbit &view, float pivot_x, float pivot_y, float elevation = 0.f );
// NDC x/y and forward depth, using the world's exact perspective convention.
std::optional<std::array<float, 3>> project( const pose &camera, float aspect,
        float x, float height, float z );

// Intersect the pointer ray with an explicit scene-relative storey plane.
std::optional<std::array<float, 2>> pointer_floor( const pose &camera, float aspect,
        float ndc_x, float ndc_y, float height = 0 );

// Game-thread-owned native vehicle pose; never retains vehicle/part pointers.
struct rider_pose {
    double world_x = 0;
    double world_y = 0;
    float eye = 1.42f;
    float vehicle_angle = 0; // authoritative confirmed native facing
    int mount_x = 0;
    int mount_y = 0;
    int storey = 0;
    bool driver = false;
    bool continuous = false;
    bool seated = false;
    bool moving = false;
    float deck_elevation = 0.f;
};

// Only interpolates already-confirmed native position. Does not accelerate,
// steer, change collision, perform a turn or update the avatar grid location.
class rider_follower
{
    public:
        // Returns native vehicle heading delta, for a free-look camera
        // which follows car steering without replacing mouse look input.
        float confirm( const rider_pose &seat, unsigned now );
        offset relative_to( const tripoint_abs_ms &origin, unsigned now ) const;
        void reset();
        bool active() const { return initialized; }
    private:
        bool initialized = false;
        rider_pose target;
        double begin_x = 0, begin_y = 0;
        float begin_eye = eye_height;
        unsigned started = 0;
        unsigned duration = 90;
};

// Presentation time only; attacks and damage are settled by native gameplay.
class swing
{
    public:
        void start( unsigned now );
        float amount( unsigned now ) const;
        void reset();
    private:
        bool active = false;
        unsigned started = 0;
};

// Presentation only: accepts confirmed positions, never movement intentions.
class follower
{
    public:
        void confirm( const tripoint_abs_ms &position, unsigned now, bool smooth = false,
                      bool continuous = false );
        offset relative_to( const tripoint_abs_ms &origin, unsigned now ) const;
        void reset();
    private:
        bool initialized = false;
        tripoint_abs_ms target = tripoint_abs_ms::zero;
        double start_x = 0;
        double start_y = 0;
        unsigned started = 0;
        unsigned duration = 100;
        bool continuous_follow = false;
        double velocity_x = 0;
        double velocity_y = 0;
        double response = 24;
        struct axis_sample {
            double position;
            double velocity;
        };
        axis_sample sample_axis( double start, double end, double velocity, unsigned now ) const;
};
} // namespace fp3d_camera
#endif
