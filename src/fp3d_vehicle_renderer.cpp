#include "fp3d_vehicle_renderer.h"

#if defined(TILES) && defined(ENABLE_FP3D)

#include <algorithm>
#include <limits>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <numeric>
#include <unordered_map>
#include <utility>
#include <vector>


#include "fp3d_geometry_vehicle.h"
#include "fp3d_gpu_camera_math.h"
#include "fp3d_materials.h"
#include "fp3d_model_profile.h"
#include "fp3d_vehicle_interior.h"
#include "fp3d_snapshot.h"

namespace fp3d_vehicle
{
body_grade fit_body_grade( const std::vector<std::array<float, 3>> &supports )
{
    if( supports.empty() ) {
        return {};
    }
    double mx = 0, my = 0, mz = 0;
    for( const auto &p : supports ) {
        mx += p[0];
        my += p[1];
        mz += p[2];
    }
    mx /= supports.size();
    my /= supports.size();
    mz /= supports.size();
    double xx = 0, xz = 0, zz = 0, xy = 0, zy = 0;
    for( const auto &p : supports ) {
        const double x = p[0] - mx;
        const double y = p[1] - my;
        const double z = p[2] - mz;
        xx += x * x;
        xz += x * z;
        zz += z * z;
        xy += x * y;
        zy += z * y;
    }
    // Fit the road plane. A bicycle only determines the grade along its
    // wheelbase, so take the minimum-norm slope for collinear supports.
    const double det = xx * zz - xz * xz;
    const double trace = xx + zz;
    double dx = 0, dz = 0;
    if( det > 1e-8 * trace * trace ) {
        dx = ( xy * zz - zy * xz ) / det;
        dz = ( zy * xx - xy * xz ) / det;
    } else if( trace > 0 ) {
        dx = xy / trace;
        dz = zy / trace;
    }
    const double cosine = 1.0 / std::sqrt( 1.0 + dx * dx + dz * dz );
    // Rotation shortens the horizontal projection. The intercept is the
    // height of the fitted road at the pivot, independent of that shortening.
    return { static_cast<float>( my - dx * mx - dz * mz ),
             static_cast<float>( dx * cosine ), static_cast<float>( dz * cosine ),
             static_cast<float>( cosine ) };
}

namespace
{

constexpr float pi = 3.14159265358979323846f;
// 2D vehicle mounts are spaced one map tile apart in X/Z, but original
// procedural cab height was just 1.40 world units (below the player's
// eye level).  Make *only closed automobile cabins* roughly 1.9 units
// tall, without resizing their mount coordinates or stretching the tires.
// This is a presentation-only transform and cannot change CDDA physics.
constexpr float enclosed_cab_vertical_scale = 1.36f;

void blend_hash( std::uint64_t &seed, std::uint64_t value )
{
    seed ^= value + 0x9e3779b97f4a7c15ULL + ( seed << 6 ) + ( seed >> 2 );
}


// One small upright sticker on a real door, not the same sprite stretched
// around every side of the entire body. The rest is same-pack-neutral metal.
template<typename Sink>
void emit_door_sticker( Sink &sink,  const std::optional<fp3d_materials::uv_rect> &art,
                   float width, float bottom, float top )
{
    if( !art ) {
        return;
    }
    sink.textured( true );
    sink.alpha_cutoff( .25f );
    sink.color( 1, 1, 1 );
    for( float side : { -.057f, .057f } ) {
        sink.begin( fp3d_geometry::primitive::quads );
        sink.normal( 0, 0, side > 0 ? 1 : -1 );
        sink.texcoord( art->left, art->bottom );
        sink.point( -.5f * width, bottom, side );
        sink.texcoord( art->right, art->bottom );
        sink.point( .5f * width, bottom, side );
        sink.texcoord( art->right, art->top );
        sink.point( .5f * width, top, side );
        sink.texcoord( art->left, art->top );
        sink.point( -.5f * width, top, side );
        sink.end();
    }
    sink.alpha_cutoff( std::nullopt );
}


struct panel_pose {
    bool along_x = true; // plane runs along local X or local Z
    float outward = 1;
    float nx = 0;
    float nz = 1;
};

// A vehicle can be an L-shaped or single-tile assembly, so never presume
// sedan geometry. Choose a side plane using REAL mounted part positions.
// Cosmetic variant hints disambiguate vertical/horizontal windshields.
// All positions remain local and independent of the car's world heading.
panel_pose panel_at( const vehicle_view &v, const part_view &p )
{
    int lo_x = p.mount_x, hi_x = p.mount_x;
    int lo_z = p.mount_y, hi_z = p.mount_y;
    bool found_frame = false;
    for( const part_view &other : v.parts ) {
        if( other.kind != role::frame ) {
            continue;
        }
        if( !found_frame ) {
            lo_x = hi_x = other.mount_x;
            lo_z = hi_z = other.mount_y;
            found_frame = true;
        } else {
            lo_x = std::min( lo_x, other.mount_x );
            hi_x = std::max( hi_x, other.mount_x );
            lo_z = std::min( lo_z, other.mount_y );
            hi_z = std::max( hi_z, other.mount_y );
        }
    }
    if( !found_frame ) {
        for( const part_view &other : v.parts ) {
            lo_x = std::min( lo_x, other.mount_x );
            hi_x = std::max( hi_x, other.mount_x );
            lo_z = std::min( lo_z, other.mount_y );
            hi_z = std::max( hi_z, other.mount_y );
        }
    }
    const float mid_x = ( lo_x + hi_x ) * .5f;
    const float mid_z = ( lo_z + hi_z ) * .5f;
    const float rx = std::abs( p.mount_x - mid_x );
    const float rz = std::abs( p.mount_y - mid_z );
    panel_pose pose;
    if( p.variant.find( "vertical" ) != std::string::npos ) {
        pose.along_x = true;
    } else if( p.variant.find( "horizontal" ) != std::string::npos ) {
        pose.along_x = false;
    } else {
        // Side panels occur at large lateral offsets, front/rear panels
        // at large longitudinal offsets. Normalize by the body footprint
        // only when one dimension has meaningful extent.
        const float dx = std::max( 1.0f, float( hi_x - lo_x ) );
        const float dz = std::max( 1.0f, float( hi_z - lo_z ) );
        pose.along_x = rz / dz >= rx / dx;
    }
    pose.outward = ( pose.along_x ? p.mount_y >= mid_z : p.mount_x >= mid_x ) ? 1 : -1;
    pose.nx = pose.along_x ? 0.0f : pose.outward;
    pose.nz = pose.along_x ? pose.outward : 0.0f;
    return pose;
}



// A generic CDDA car is NOT an array of independent furniture blocks.
// Different parts (frame, door, window, roof, trunk, equipment, wheels) often
// occupy the SAME mount cell. Combine them into one coherent body footprint;
// only visible, actually installed parts contribute. Bikes and custom open
// frames keep their mechanical presentation instead of gaining phantom walls.
using color3 = std::array<float, 3>;

struct shell_cell {
    bool frame = false;
    bool broken_frame = false;
    bool wheel = false; // wheel arch must stay open in painted side panel
    bool body = false;
    bool body_broken = false;
    bool halfboard = false; // thin waist panel, not an opaque greenhouse wall
    bool door = false;
    bool door_open = false;
    bool door_broken = false;
    bool glazing = false;
    bool window = false;
    bool window_broken = false;
    bool roof = false;
    bool broken_roof = false;
    const part_view *body_art = nullptr;
    const part_view *door_art = nullptr;
    const part_view *window_art = nullptr;
    const part_view *roof_art = nullptr;
    const part_view *armor_art = nullptr;
    bool steel_plate = false;
};



struct shell_profile {
    using key = std::pair<int, int>;
    std::map<key, shell_cell> cells;
    bool enclosed = false;
    bool pedal_cycle = false;
    bool railway = false;
    // CDDA 0.I's Electric Tandem Cabin Motorcycle inherits a three-wide
    // Supercompact Tandem Car body, but its TWO motorbike wheels share the
    // same centerline. Do not treat its rear wheel as a side car wheel.
    bool centerline_motorcycle_cabin = false;
    std::array<float, 3> paint{ .40f, .43f, .47f };
};

shell_profile build_shell( const vehicle_view &v )
{
    shell_profile profile;
    unsigned frame_count = 0;
    unsigned roof_count = 0;
    unsigned edge_count = 0;
    unsigned doors = 0;
    unsigned windows = 0;
    unsigned narrow_wheels = 0;
    unsigned total_wheels = 0;
    int first_wheel_y = 0;
    bool same_wheel_centerline = true;
    const part_view *paint_source = nullptr;
    int paint_priority = -1;
    for( const part_view &part : v.parts ) {
        if( part.id == "foot_pedals" || part.id.find( "wheel_bicycle" ) == 0 ||
            part.id == "wheel_unicycle" || part.id == "wheel_tricycle" ) {
            profile.pedal_cycle = true;
        }
        if( part.kind == role::wheel ) {
            profile.railway |= part.id.find( "rail_wheel" ) == 0;
            // Native centreline bicycle/motorbike wheels must not be
            // reinterpreted as left/right wheels of a four-wheeled sedan.
            profile.cells[{part.mount_x,part.mount_y}].wheel = true;
            if( total_wheels == 0 ) {
                first_wheel_y = part.mount_y;
            } else if( part.mount_y != first_wheel_y ) {
                same_wheel_centerline = false;
            }
            ++total_wheels;
            if( part.id.find( "motorbike" ) != std::string::npos ) {
                ++narrow_wheels;
            }
            continue;
        }
        const bool shell_part = part.kind == role::frame || part.kind == role::body ||
                                part.kind == role::roof || part.kind == role::door ||
                                part.kind == role::window || part.kind == role::armor;
        if( !shell_part ) {
            continue;
        }
        auto &cell = profile.cells[{ part.mount_x, part.mount_y }];
        switch( part.kind ) {
            case role::frame:
                cell.frame = true;
                cell.broken_frame = part.broken;
                ++frame_count;
                break;
            case role::body:
                cell.body = true;
                cell.halfboard = cell.halfboard ||
                                 part.id.find( "halfboard" ) != std::string::npos;
                if( !cell.body_art || ( cell.body_art->broken && !part.broken ) ) {
                    cell.body_art = &part;
                    cell.body_broken = part.broken;
                }
                ++edge_count;
                break;
            case role::door:
                cell.door = true;
                cell.door_open = part.open;
                cell.door_broken = part.broken;
                cell.door_art = &part;
                cell.glazing = part.glazed_door && !part.broken;
                ++doors;
                ++edge_count;
                break;
            case role::window:
                cell.window = true;
                cell.window_art = &part;
                cell.window_broken = part.broken;
                ++windows;
                ++edge_count;
                break;
            case role::roof:
                cell.roof = true;
                cell.broken_roof = part.broken;
                cell.roof_art = &part;
                ++roof_count;
                break;
            case role::armor:
                if( part.id == "plating_military" ) {
                    cell.armor_art = &part;
                } else if( part.id == "plating_steel" && !part.broken ) {
                    cell.steel_plate = true;
                }
                break;
            default:
                break;
        }
        const int priority = part.broken ? 0 :
                             part.kind == role::roof ? 5 :
                             part.kind == role::body ?
                             ( part.id.find( "board" ) != std::string::npos ? 4 : 2 ) :
                             part.kind == role::door ? 3 :
                             part.id == "plating_military" ? 2 : -1;
        if( priority > paint_priority &&
            fp3d_materials::vehicle_body_color( fp3d_materials::vehicle_key( part ) ) ) {
            paint_source = &part;
            paint_priority = priority;
        }
    }
    // Native military plating can be the only fitted bonnet/end skin.
    // Integrate it into the existing frame outline, never over actual glass,
    // an installed door or a roof. Internal floor plating is not a wall.
    std::map<int, std::pair<int, int>> frame_rows;
    for( const auto &[mount, cell] : profile.cells ) {
        if( !cell.frame ) {
            continue;
        }
        auto [row, inserted] = frame_rows.try_emplace( mount.first, mount.second, mount.second );
        if( !inserted ) {
            row->second.first = std::min( row->second.first, mount.second );
            row->second.second = std::max( row->second.second, mount.second );
        }
    }
    for( auto &[mount, cell] : profile.cells ) {
        if( !cell.armor_art || !cell.frame || cell.body || cell.door || cell.window || cell.roof ||
            frame_rows.empty() ) {
            continue;
        }
        const auto &span = frame_rows.at( mount.first );
        if( mount.first == frame_rows.begin()->first || mount.first == frame_rows.rbegin()->first ||
            mount.second == span.first || mount.second == span.second ) {
            cell.body = true;
            cell.body_art = cell.armor_art;
            cell.body_broken = cell.armor_art->broken;
            ++edge_count;
        }
    }
    if( paint_source ) {
        profile.paint = *fp3d_materials::vehicle_body_color(
                            fp3d_materials::vehicle_key( *paint_source ) );
    }
    // A missing atlas swatch should not turn every line of vehicles into
    // the same gray primer. Base fallback liveries on installed equipment.
    if( profile.railway ) {
        const bool powered = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.kind == role::engine;
        } );
        profile.paint = powered ? color3{ .21f, .33f, .41f } : color3{ .63f, .67f, .69f };
    } else if( !paint_source && total_wheels > 0 ) {
        const bool armored = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.id == "plating_military";
        } );
        profile.paint = armored ? color3{ .29f, .34f, .25f } :
                        roof_count >= 12 ? color3{ .57f, .63f, .64f } :
                        total_wheels > 4 ? color3{ .46f, .285f, .205f } : color3{ .255f, .405f, .52f };
    }
    // A car with a torn-off roof is still a car: the former >=2 roof
    // rule silently dropped wrecks back to the bare scaffolding renderer.
    // A bike or pushcart has neither a substantial perimeter nor a
    // cabin opening, and stays in the open-frame rendering path.
    profile.enclosed = frame_count >= 5 && edge_count >= 3 &&
                       ( roof_count >= 1 || ( doors >= 2 && windows >= 1 ) );
    // Pedals installed in a wide custom vehicle do not make it a bicycle.
    if( profile.pedal_cycle ) {
        const auto frame = std::find_if( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.kind == role::frame;
        } );
        profile.pedal_cycle = !profile.enclosed && frame != v.parts.end() &&
                             std::all_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
            return p.kind != role::frame || p.mount_y == frame->mount_y;
        } );
    }
    // Detect inherited special compact-bike assemblies from their
    // ACTUAL current mounted parts. Works after swapping batteries, doors,
    // model names or translations; stripped/modified wheel layouts fall
    // back to the generic correct native-part rendering path.
    profile.centerline_motorcycle_cabin =
        profile.enclosed && roof_count >= 1 && frame_count >= 5 &&
        total_wheels == 2 && narrow_wheels == 2 && same_wheel_centerline;
    return profile;
}

// For closed cars draw only a single continuous outer lower body around the
// original mounts. This is what the prior renderer was missing: standalone
// frame slabs and 2m-tall glass squares formed an exposed steel scaffold.
// Every side is conditioned on a real external edge; modded L-shaped vehicles
// retain their exact native outline.

// V5: A car is a continuous front / cabin / rear silhouette, not a stack
// of one red cube for each vpart. +X is the vehicle's native forward axis;
// +Z is its local right side. All dimensions are from real CDDA mounts.
// A special purpose car without enough native roof/body stays a rigid,
// open-frame vehicle rather than receiving a fictitious sedan.
struct point3 {
    float x = 0;
    float y = 0;
    float z = 0;
};

struct visual_pose_delta {
    float x = 0.f;
    float z = 0.f;
    float heading = 0.f;
};

struct visual_pose_state {
    tripoint_abs_ms origin = tripoint_abs_ms::zero;
    int pivot_x = 0;
    int pivot_y = 0;
    float heading = 0.f;
    std::uint64_t last_seen = 0;
    std::uint64_t started = 0;
    visual_pose_delta begin;
};

static thread_local std::unordered_map<std::uintptr_t, visual_pose_state> visual_poses;

visual_pose_delta pose_at( const visual_pose_state &state, std::uint64_t now )
{
    const float t = std::clamp( static_cast<float>( now - state.started ) / 90.f, 0.f, 1.f );
    const float remainder = 1.f - t * t * ( 3.f - 2.f * t );
    return { state.begin.x * remainder, state.begin.z * remainder, state.begin.heading * remainder };
}

bool is_ridden_vehicle( const vehicle_view &v, const fp3d_snapshot::scene_snapshot &scene )
{
    if( !scene.rider || scene.rider->storey != v.origin.z() ) {
        return false;
    }
    const auto &r = *scene.rider;
    const double radians = v.angle_degrees * 3.14159265358979323846 / 180.0;
    const double dx = r.mount_x - v.pivot_x;
    const double dz = r.mount_y - v.pivot_y;
    return std::abs( r.world_x - ( v.origin.x() + std::cos( radians ) * dx -
                                  std::sin( radians ) * dz ) ) < .02 &&
           std::abs( r.world_y - ( v.origin.y() + std::sin( radians ) * dx +
                                  std::cos( radians ) * dz ) ) < .02;
}

visual_pose_delta vehicle_visual_pose( const vehicle_view &v,
                                      const fp3d_snapshot::scene_snapshot &scene,
                                      std::uint64_t now, const fp3d_camera::offset *rider_visual )
{
    if( v.continuous ) {
        return { v.root_offset[0], v.root_offset[1], 0.f };
    }
    if( !now || !v.render_identity ) {
        return {};
    }
    auto &state = visual_poses[v.render_identity];
    if( is_ridden_vehicle( v, scene ) && rider_visual ) {
        state = { v.origin, v.pivot_x, v.pivot_y, v.angle_degrees, now, now, {} };
        // The camera and seated avatar already use the rider follower.
        // Use that exact confirmed seat displacement for the ridden shell.
        const auto &r = *scene.rider;
        return { rider_visual->x - static_cast<float>( r.world_x - scene.origin.x() ),
                 rider_visual->y - static_cast<float>( r.world_y - scene.origin.y() ), 0.f };
    }
    const bool reset = !state.last_seen || now < state.last_seen ||
                       now - state.last_seen > 1000 || state.origin.z() != v.origin.z() ||
                       state.pivot_x != v.pivot_x || state.pivot_y != v.pivot_y ||
                       is_ridden_vehicle( v, scene );
    if( reset ) {
        state = { v.origin, v.pivot_x, v.pivot_y, v.angle_degrees, now, now, {} };
        return {};
    }
    const auto step = state.origin - v.origin;
    const float turn = std::remainder( state.heading - v.angle_degrees, 360.f );
    if( step.x() || step.y() || std::abs( turn ) > .0001f ) {
        const auto current = pose_at( state, now );
        // Only interpolate a small confirmed step. Teleports, changed
        // pivots and storeys snap to the native pose.
        if( std::abs( step.x() ) <= 2 && std::abs( step.y() ) <= 2 &&
            std::abs( turn ) <= 90.f ) {
            state.begin = { current.x + step.x(), current.z + step.y(), current.heading + turn };
            if( std::abs( state.begin.x ) > 3.f || std::abs( state.begin.z ) > 3.f ) {
                state.begin = {};
            }
        } else {
            state.begin = {};
        }
        state.origin = v.origin;
        state.heading = v.angle_degrees;
        state.started = now;
    }
    state.last_seen = now;
    return pose_at( state, now );
}

struct door_visual_state {
    bool target_open = false;
    std::uint64_t started = 0;
    std::uint64_t last_seen = 0;
    float begin = 0.f;
    int mount_x = 0;
    int mount_y = 0;
    std::string id;
};
static thread_local std::map<std::pair<std::uintptr_t, int>, door_visual_state> door_poses;

struct attachment_visual_state {
    std::uint64_t tick = 0;
    float phase = 0.f;
    bool running = false;
    int mount_x = 0;
    int mount_y = 0;
    std::string id;
};
static thread_local std::map<std::pair<std::uintptr_t, int>, attachment_visual_state> attachment_poses;

float attachment_phase( const vehicle_view &v, const part_view &part, std::uint64_t now )
{
    if( !now || !v.render_identity || part.index < 0 || part.broken ||
        ( part.id != "rockwheel" && part.id.find( "reaper" ) != 0 ) ) {
        return 0.f;
    }
    auto &state = attachment_poses[{ v.render_identity, part.index }];
    const bool running = part.enabled && v.engine_running && v.velocity_vmi != 0;
    if( !state.tick || now < state.tick || now - state.tick > 1000 ||
        state.id != part.id || state.mount_x != part.mount_x || state.mount_y != part.mount_y ) {
        state = { now, 0.f, running, part.mount_x, part.mount_y, part.id };
    } else {
        if( state.running ) {
            const auto dt = std::min<std::uint64_t>( now - state.tick, 100 );
            state.phase = std::fmod( state.phase + dt * ( part.id == "rockwheel" ? .014f : .034f ),
                                    2.f * pi );
        }
        state.tick = now;
        state.running = running;
    }
    return state.phase;
}

float door_fraction( const door_visual_state &state, std::uint64_t now )
{
    const float t = std::clamp( static_cast<float>( now - state.started ) / 180.f, 0.f, 1.f );
    const float smooth = t * t * ( 3.f - 2.f * t );
    return state.begin + ( ( state.target_open ? 1.f : 0.f ) - state.begin ) * smooth;
}

std::optional<vehicle_view> animated_doors( const vehicle_view &v, std::uint64_t now )
{
    std::optional<vehicle_view> copy;
    if( !now || !v.render_identity ) {
        return copy;
    }
    for( size_t i = 0; i < v.parts.size(); ++i ) {
        const auto &part = v.parts[i];
        if( part.kind != role::door || part.broken ) {
            continue;
        }
        const auto key = std::make_pair( v.render_identity, part.index );
        auto &state = door_poses[key];
        if( !state.last_seen || now < state.last_seen || now - state.last_seen > 1000 ||
            state.mount_x != part.mount_x || state.mount_y != part.mount_y || state.id != part.id ) {
            state = { part.open, now, now, part.open ? 1.f : 0.f,
                      part.mount_x, part.mount_y, part.id };
        } else if( state.target_open != part.open ) {
            state.begin = door_fraction( state, now );
            state.started = now;
            state.target_open = part.open;
        }
        state.last_seen = now;
        if( now - state.started >= 180 ||
            state.begin == ( state.target_open ? 1.f : 0.f ) ) {
            continue;
        }
        if( !copy ) {
            copy = v;
        }
        // Remove the stationary shell panel throughout both directions.
        // The modular leaf and its native glazing share this fraction.
        copy->parts[i].open = true;
        copy->parts[i].visual_open_fraction = door_fraction( state, now );
    }
    return copy;
}

struct vehicle_transform {
    tripoint_rel_ms offset;
    visual_pose_delta visual;
    body_grade grade;
    float cosine;
    float sine;
    float scale;

    vehicle_transform( const vehicle_view &v, const fp3d_snapshot::scene_snapshot &scene,
                       const shell_profile &profile, visual_pose_delta delta = {} ) :
        offset( v.origin - scene.origin ), visual( delta ), grade( v.grade ),
        cosine( std::cos( ( v.angle_degrees + visual.heading ) * pi / 180.f ) ),
        sine( std::sin( ( v.angle_degrees + visual.heading ) * pi / 180.f ) ),
        scale( profile.enclosed ? enclosed_cab_vertical_scale : 1.f ) {}

    point3 position( const point3 &p, float vertical_scale ) const {
        const auto q = grade.rotate( cosine * p.x - sine * p.z, p.y * vertical_scale,
                                     sine * p.x + cosine * p.z );
        return { offset.x() + visual.x + q[0],
                 offset.z() * fp3d_camera::floor_height + grade.lift + q[1],
                 offset.y() + visual.z + q[2] };
    }
    point3 local_eye( fp3d_camera::offset camera ) const {
        const float x = camera.x - offset.x() - visual.x;
        const float z = camera.y - offset.y() - visual.z;
        const auto q = grade.rotate( x, camera.height - offset.z() * fp3d_camera::floor_height -
                                     grade.lift, z, true );
        return { cosine * q[0] + sine * q[2], q[1] / scale, -sine * q[0] + cosine * q[2] };
    }
};

struct panel_transform {
    panel_pose panel;
    float tx;
    float tz;
    float sine;
    float cosine;
    float hinge = 0.f;

    panel_transform( const vehicle_view &v, const part_view &part, bool tall = false ) :
        panel( panel_at( v, part ) ) {
        const float depth = part.kind == role::door ? .48f : part.kind == role::armor ? .49f : .34f;
        tx = part.mount_x - v.pivot_x + panel.nx * depth;
        tz = part.mount_y - v.pivot_y + panel.nz * depth;
        const float fraction = part.visual_open_fraction >= 0.f ?
                               part.visual_open_fraction : ( part.open ? 1.f : 0.f );
        const bool sliding = tall && part.open && part.id == "door_sliding";
        if( sliding ) {
            tx += fraction * ( panel.along_x ? -.82f : panel.nx * .08f );
            tz += fraction * ( panel.along_x ? panel.nz * .08f : -.82f );
        }
        const bool hinged = part.kind == role::door && part.open &&
                            !( tall && ( sliding || part.id == "door_shutter" ) );
        // Both side doors pivot at the edge toward the front of the vehicle (+X).
        const float hinge_side = panel.along_x ? 1.f : panel.outward;
        hinge = hinged ? .43f * hinge_side : 0.f;
        const float angle = hinged ? panel.outward * hinge_side *
                            77.f * pi / 180.f * fraction : 0.f;
        sine = std::sin( angle );
        cosine = std::cos( angle );
    }

    point3 direction( const point3 &p ) const {
        const float x = cosine * p.x + sine * p.z;
        const float z = -sine * p.x + cosine * p.z;
        return { panel.along_x ? x : z, p.y, panel.along_x ? z : -x };
    }

    point3 position( const point3 &p ) const {
        point3 rotated = direction( { p.x - hinge, p.y, p.z } );
        rotated.x += tx + ( panel.along_x ? hinge : 0.f );
        rotated.z += tz - ( panel.along_x ? 0.f : hinge );
        return rotated;
    }
};

color3 part_paint( const part_view *part, const color3 &fallback )
{
    return part ? fp3d_materials::vehicle_body_color(
               fp3d_materials::vehicle_key( *part ) ).value_or( fallback ) : fallback;
}

color3 shade_paint( const color3 &paint, float factor )
{
    return { paint[0] * factor, paint[1] * factor, paint[2] * factor };
}

float panel_wear( const part_view *part )
{
    return part ? ( part->broken ? 1.f : 1.f - std::clamp( part->health, 0.f, 1.f ) ) : 0.f;
}

color3 worn_coating( const color3 &paint, const part_view *part )
{
    const float wear = panel_wear( part );
    return shade_paint( paint, 1.f - .27f * wear );
}

point3 quad_normal( const point3 &a, const point3 &b, const point3 &d )
{
    const point3 u{ b.x - a.x, b.y - a.y, b.z - a.z };
    const point3 v{ d.x - a.x, d.y - a.y, d.z - a.z };
    return { u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x };
}

template<typename Sink>
void emit_painted_quad( Sink &sink,  const point3 &a, const point3 &b,
                   const point3 &c, const point3 &d, const color3 &paint )
{
    // Some tapered panels and wheel caps collapse one quad corner.
    // Never submit a zero-area face or use its undefined normal for lighting.
    const auto n1 = quad_normal( a, b, c );
    const auto n2 = quad_normal( a, c, d );
    const auto valid = []( const point3 &n ) {
        return n.x * n.x + n.y * n.y + n.z * n.z > 1.e-16f;
    };
    const bool first = valid( n1 );
    const bool second = valid( n2 );
    if( !first && !second ) {
        return;
    }
    sink.textured( false );
    sink.color( paint[0], paint[1], paint[2] );
    if( first && second ) {
        const auto normal = quad_normal( a, b, d );
        const auto &n = valid( normal ) ? normal : n1;
        sink.begin( fp3d_geometry::primitive::quads );
        sink.normal( n.x, n.y, n.z );
        for( const point3 &p : { a, b, c, d } ) {
            sink.point( p.x, p.y, p.z );
        }
    } else {
        const auto &n = first ? n1 : n2;
        sink.begin( fp3d_geometry::primitive::triangles );
        sink.normal( n.x, n.y, n.z );
        for( const point3 &p : { a, first ? b : c, first ? c : d } ) {
            sink.point( p.x, p.y, p.z );
        }
    }
    sink.end();
}


// V10: A frame is not a GL_LINE and not a paper-thin painted QUAD.
// Construct a real six-sided beam between native-cabin connection points.
// This is entirely visual (no new vehicle parts/collision or seat mounts).
template<typename Quad>
void cabin_frame_beam( const Quad &quad, const point3 &a, const point3 &b,
                       float thickness, const color3 &paint )
{
    const point3 axis{ b.x - a.x, b.y - a.y, b.z - a.z };
    const float length = std::sqrt( axis.x * axis.x +
                                    axis.y * axis.y + axis.z * axis.z );
    if( length < .001f || thickness <= 0 ) {
        return;
    }
    const point3 d{ axis.x / length, axis.y / length, axis.z / length };
    const point3 ref = std::abs( d.y ) > .92f ? point3{ 1.f, 0.f, 0.f } :
                       point3{ 0.f, 1.f, 0.f };
    // Cross products yield an orthonormal frame for beams of any slope:
    // vertical pillars, inward-canted A/C posts and horizontal roof rails.
    const point3 u_raw{ d.y * ref.z - d.z * ref.y,
                        d.z * ref.x - d.x * ref.z,
                        d.x * ref.y - d.y * ref.x };
    const float ul = std::sqrt( u_raw.x * u_raw.x + u_raw.y * u_raw.y + u_raw.z * u_raw.z );
    if( ul < .001f ) {
        return;
    }
    const float h = thickness * .5f;
    const point3 u{ u_raw.x * h / ul, u_raw.y * h / ul, u_raw.z * h / ul };
    const point3 w{ ( d.y * u.z - d.z * u.y ),
                    ( d.z * u.x - d.x * u.z ),
                    ( d.x * u.y - d.y * u.x ) };
    const auto corner = [&]( const point3 &origin, int sx, int sw ) -> point3 {
        return { origin.x + sx * u.x + sw * w.x,
                 origin.y + sx * u.y + sw * w.y,
                 origin.z + sx * u.z + sw * w.z };
    };
    const auto face = [&]( int sx0, int sw0, int sx1, int sw1 ) {
        quad( corner( a, sx0, sw0 ), corner( a, sx1, sw1 ),
                      corner( b, sx1, sw1 ), corner( b, sx0, sw0 ), paint );
    };
    face( 1, 1, -1, 1 );
    face( -1, 1, -1, -1 );
    face( -1, -1, 1, -1 );
    face( 1, -1, 1, 1 );
    quad( corner( a, -1, 1 ), corner( a, 1, 1 ),
                  corner( a, 1, -1 ), corner( a, -1, -1 ), paint );
    quad( corner( b, 1, 1 ), corner( b, -1, 1 ),
                  corner( b, -1, -1 ), corner( b, 1, -1 ), paint );
}



float rotor_radius( const part_view &part )
{
    if( part.id == "small_civilian_rotors" ) {
        return 4.f;
    }
    if( part.id == "heavy_duty_military_rotor" ) {
        return 7.5f;
    }
    if( part.id == "heavy_duty_military_blackhawk_rotors" ) {
        return 8.f;
    }
    if( part.id == "heavy_duty_military_osprey_rotors" ) {
        return 5.5f;
    }
    return 0.f;
}

bool aircraft_part( const part_view &part )
{
    return rotor_radius( part ) > 0.f || part.id.find( "engine_turbine_" ) == 0 ||
           part.id == "black_box";
}

struct silhouette {
    enum class shape { wagon, sedan, hatchback, pickup, van };
    shape body_type = shape::wagon;
    bool usable = false;
    int x_min = 0, x_max = 0;
    int z_min = 0, z_max = 0;
    int roof_x_min = 0, roof_x_max = 0;
    float left = 0, right = 0;
    float roof_left = 0, roof_right = 0;
    std::optional<int> front_glass_row;
    std::optional<int> rear_glass_row;
    float roof_rise = 0.f;
    bool heavy_truck = false;
    bool cargo_trailer = false;
    bool armored_chassis = false;
    bool wooden_wagon = false;
    bool rail_cabin = false;
    bool aircraft = false;
    std::map<int, std::pair<int, int>> native_roof_rows;
    std::optional<int> cargo_bulkhead;
    std::map<int, std::pair<int, int>> rows;

    float rise_at( int x ) const {
        return cargo_bulkhead && x >= *cargo_bulkhead ? .10f : roof_rise;
    }
};

silhouette build_silhouette( const vehicle_view &v, const shell_profile &profile )
{
    silhouette result;
    result.aircraft = std::any_of( v.parts.begin(), v.parts.end(), aircraft_part ) &&
                      std::none_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::wheel;
    } );
    bool first_frame = true;
    bool first_roof = true;
    int roof_z_min = 0;
    int roof_z_max = 0;
    for( const auto &[pos, cell] : profile.cells ) {
        const int x = pos.first;
        const int z = pos.second;
        if( cell.frame ) {
            if( first_frame ) {
                result.x_min = result.x_max = x;
                result.z_min = result.z_max = z;
                first_frame = false;
            } else {
                result.x_min = std::min( result.x_min, x );
                result.x_max = std::max( result.x_max, x );
                result.z_min = std::min( result.z_min, z );
                result.z_max = std::max( result.z_max, z );
            }
            auto it = result.rows.find( x );
            if( it == result.rows.end() ) {
                result.rows.emplace( x, std::make_pair( z, z ) );
            } else {
                it->second.first = std::min( it->second.first, z );
                it->second.second = std::max( it->second.second, z );
            }
        }
        if( cell.roof ) {
            auto [row, inserted] = result.native_roof_rows.try_emplace( x, z, z );
            if( !inserted ) {
                row->second.first = std::min( row->second.first, z );
                row->second.second = std::max( row->second.second, z );
            }
            if( first_roof ) {
                result.roof_x_min = result.roof_x_max = x;
                roof_z_min = roof_z_max = z;
                first_roof = false;
            } else {
                result.roof_x_min = std::min( result.roof_x_min, x );
                result.roof_x_max = std::max( result.roof_x_max, x );
                roof_z_min = std::min( roof_z_min, z );
                roof_z_max = std::max( roof_z_max, z );
            }
        }
    }
    if( first_frame || !profile.enclosed ) {
        return result;
    }
    if( first_roof ) {
        result.roof_x_min = result.x_min;
        result.roof_x_max = result.x_max;
        roof_z_min = result.z_min;
        roof_z_max = result.z_max;
    }
    // Each intact transverse section owns its floor and side geometry. Leave
    // gaps between sections and send parts on damaged rows to the modular path.
    for( auto row = result.rows.begin(); row != result.rows.end(); ) {
        const auto &[x, span] = *row;
        bool intact = true;
        for( int z = span.first; z <= span.second; ++z ) {
            const auto frame = profile.cells.find( {x, z} );
            if( frame == profile.cells.end() || !frame->second.frame ||
                frame->second.broken_frame ) {
                intact = false;
                break;
            }
        }
        if( intact ) {
            ++row;
        } else {
            row = result.rows.erase( row );
        }
    }
    result.usable = !result.rows.empty();
    result.left = result.z_min - .46f - v.pivot_y;
    result.right = result.z_max + .46f - v.pivot_y;
    // A 4-tile-wide CDDA sedan has 2 inner roof tiles. Lean the A/B/C
    // pillars inward to connect the bonnet and side walls to that roof.
    result.roof_left = std::max( result.left + .39f,
                                roof_z_min - .78f - v.pivot_y );
    result.roof_right = std::min( result.right - .39f,
                                 roof_z_max + .78f - v.pivot_y );
    const int rear_overhang = result.roof_x_min - result.x_min;
    const int front_overhang = result.x_max - result.roof_x_max;
    bool native_open_cargo_bed = false;
    for( const part_view &part : v.parts ) {
        if( part.mount_x < result.roof_x_min &&
            ( part.id.find( "cargo_space" ) != std::string::npos ||
              part.id.find( "flatbed" ) != std::string::npos ||
              part.id.find( "aisle" ) != std::string::npos ) ) {
            native_open_cargo_bed = true;
            break;
        }
    }
    const int roof_length = result.roof_x_max - result.roof_x_min + 1;
    if( rear_overhang >= 2 && native_open_cargo_bed ) {
        result.body_type = silhouette::shape::pickup;
    } else if( rear_overhang <= 1 && roof_length >= 3 ) {
        // A wagon/SUV extends its long roof almost to the rear bumper.
        result.body_type = silhouette::shape::wagon;
    } else if( rear_overhang >= 1 ) {
        result.body_type = roof_length <= 1 ?
                           silhouette::shape::hatchback :
                           silhouette::shape::sedan;
    } else if( front_overhang < 1 ) {
        result.body_type = silhouette::shape::van;
    }
    const int length = result.x_max - result.x_min + 1;
    const int width = result.z_max - result.z_min + 1;
    int aisles = 0;
    int side_windows = 0;
    bool fitted_bed = false;
    bool emergency_beacon = false;
    bool fitted_kitchen = false;
    bool fitted_bench = false;
    bool fitted_van_door = false;
    bool rear_shutter = false;
    std::map<int, int> transverse_boards;
    for( const part_view &part : v.parts ) {
        aisles += part.id == "aisle" || part.id == "aisle_curtain";
        side_windows += part.kind == role::window &&
                        part.mount_x > result.roof_x_min && part.mount_x < result.roof_x_max &&
                        ( part.mount_y == result.z_min || part.mount_y == result.z_max );
        fitted_bed |= part.id == "bed";
        emergency_beacon |= part.id == "light_red" || part.id == "light_blue";
        fitted_kitchen |= part.id == "veh_tools_kitchen";
        fitted_bench |= part.id == "metal_bench";
        fitted_van_door |= part.id == "door_motor" || part.id == "door_sliding";
        rear_shutter |= part.id == "door_shutter" && part.mount_x == result.x_min;
        if( ( part.id == "board" || part.id == "hdboard" ) &&
            part.mount_x < result.roof_x_max && part.mount_x > result.roof_x_min &&
            part.variant == "horizontal_front" ) {
            ++transverse_boards[part.mount_x];
        }
    }
    if( width >= 5 && length >= 7 && roof_length >= 4 ) {
        if( rear_shutter && !transverse_boards.empty() ) {
            result.roof_rise = .51f;
            result.cargo_bulkhead = transverse_boards.rbegin()->first;
        } else if( length >= 10 && aisles >= 3 && side_windows >= 6 ) {
            result.roof_rise = .39f;
        } else if( fitted_bed && fitted_kitchen && aisles >= 2 ) {
            result.roof_rise = .43f;
        } else if( ( aisles >= 2 || fitted_bench ) && !transverse_boards.empty() ) {
            result.roof_rise = .31f;
        }
    } else if( width == 4 && length >= 6 && length <= 8 && roof_length >= 3 &&
               ( fitted_van_door || ( fitted_bed && fitted_kitchen ) ) ) {
        result.roof_rise = .22f;
    }
    // Recognize heavy vehicles from installed parts, not prototype names.
    const bool wide_wheels = std::count_if( v.parts.begin(), v.parts.end(),
    []( const part_view &part ) {
        return part.kind == role::wheel &&
               ( part.id == "wheel_wide" || part.id == "wheel_armor" );
    } ) >= 2;
    const bool driven = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &part ) {
        return part.kind == role::seat || part.id == "controls" || part.kind == role::engine;
    } );
    result.armored_chassis = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &part ) {
        return part.kind == role::armor && part.id == "plating_military";
    } );
    result.wooden_wagon = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &part ) {
        return part.kind == role::frame && part.id == "frame_wood";
    } ) && std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &part ) {
        return part.kind == role::roof && ( part.id == "roof_cloth" || part.id == "roof_wood" );
    } );
    if( result.wooden_wagon && roof_length >= 2 ) {
        result.roof_rise = std::max( result.roof_rise, .26f );
    }
    result.heavy_truck = wide_wheels && width >= 4 && length >= 5;
    result.cargo_trailer = result.heavy_truck && !driven && rear_shutter &&
                           roof_length >= 4;
    if( result.cargo_trailer ) {
        result.roof_rise = std::max( result.roof_rise, .57f );
        result.cargo_bulkhead.reset();
    } else if( result.heavy_truck && driven && !first_roof ) {
        // The compact armored cabin is lower than the open-bed cargo truck.
        const float rise = result.armored_chassis && roof_length >= 2 ? .18f : .28f;
        result.roof_rise = std::max( result.roof_rise, rise );
    }
    // A medical box body has a raised patient compartment and a lower cab.
    // Recognize the fitted bed, aisle, warning lamps and real bulkhead rather
    // than a prototype name (player conversions use the same geometry).
    if( result.heavy_truck && emergency_beacon && fitted_bed && aisles >= 2 &&
        !transverse_boards.empty() && roof_length >= 4 ) {
        result.roof_rise = std::max( result.roof_rise, .51f );
        result.cargo_bulkhead = transverse_boards.rbegin()->first;
    }
    result.rail_cabin = !first_roof && width >= 4 && roof_length >= 3 &&
                        std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::wheel && p.id.find( "rail_wheel" ) == 0;
    } );
    if( result.aircraft && !first_roof && roof_length >= 2 ) {
        result.roof_rise = std::max( result.roof_rise, .20f );
        result.cargo_bulkhead.reset();
    }
    if( result.rail_cabin ) {
        result.roof_rise = std::max( result.roof_rise, .60f );
        result.cargo_bulkhead.reset();
    }
    if( result.roof_rise > 0.f && !( result.heavy_truck && !result.cargo_trailer &&
                                    result.body_type == silhouette::shape::pickup ) ) {
        result.body_type = silhouette::shape::van;
    }
    for( const part_view &part : v.parts ) {
        // Damaged glass still defines the shape of the surrounding sheet
        // metal. Only intact, closed panes are emitted by end_glass().
        if( part.kind == role::window && result.rows.count( result.roof_x_max ) &&
            result.rows.count( part.mount_x ) && part.id.find( "windshield" ) != std::string::npos ) {
            // A cab-over vehicle can mount its upright windscreen directly
            // under the last roof row. A sloped screen one row ahead wins.
            if( part.mount_x == result.roof_x_max + 1 ||
                ( part.mount_x == result.roof_x_max && !result.front_glass_row &&
                  part.variant == "horizontal_front" ) ) {
                result.front_glass_row = part.mount_x;
            }
        }
        if( part.broken || part.open ) {
            continue;
        }
        if( ( part.kind == role::window || ( part.kind == role::door && part.glazed_door ) ) &&
            result.rows.count( part.mount_x ) && result.rows.count( result.roof_x_min ) ) {
            // A pickup's rear glass ends the cab rather than the cargo bed.
            if( part.kind == role::window && part.variant == "horizontal_rear" &&
                part.mount_x >= result.roof_x_min - 1 && part.mount_x <= result.roof_x_min ) {
                result.rear_glass_row = part.mount_x;
            } else if( !result.rear_glass_row && part.mount_x == result.x_min ) {
                result.rear_glass_row = part.mount_x;
            }
        }
    }
    return result;
}

// V12: each native frame row has its OWN exterior contour. Global min/max
// width is valid only for a rectangular vehicle; tapered cars and irregular
// original assemblies must not inherit a fictitious full-width end cap.
float native_side_at_row( const vehicle_view &v, const silhouette &shape,
                          int x, bool right )
{
    const auto row = shape.rows.find( x );
    if( row == shape.rows.end() ) {
        return right ? shape.right : shape.left;
    }
    return float( right ? row->second.second : row->second.first ) +
           ( right ? .46f : -.46f ) - v.pivot_y;
}

float native_roof_edge_at_row( const vehicle_view &v,
                               const shell_profile &profile,
                               const silhouette &shape, int x, bool right )
{
    if( shape.roof_rise > 0.f ) {
        return native_side_at_row( v, shape, x, right ) + ( right ? -.06f : .06f );
    }
    bool found = false;
    int min_z = 0, max_z = 0;
    for( const auto &[mount, cell] : profile.cells ) {
        if( mount.first != x || !cell.roof || cell.broken_roof ) {
            continue;
        }
        if( !found ) {
            min_z = max_z = mount.second;
            found = true;
        } else {
            min_z = std::min( min_z, mount.second );
            max_z = std::max( max_z, mount.second );
        }
    }
    if( !found ) {
        return right ? shape.roof_right : shape.roof_left;
    }
    // Native roof graphics can overhang their roof-mount centres, but never
    // overhang beyond the actual side wall of this longitudinal frame row.
    const float lower = native_side_at_row( v, shape, x, false ) + .18f;
    const float upper = native_side_at_row( v, shape, x, true ) - .18f;
    const float roof_edge = float( right ? max_z : min_z ) +
                            ( right ? .78f : -.78f ) - v.pivot_y;
    return std::clamp( roof_edge, lower, upper );
}

bool roof_supports( const shell_profile &profile, int x, int z )
{
    int column = z;
    int distance = std::numeric_limits<int>::max();
    for( const auto &[mount, cell] : profile.cells ) {
        const int separation = std::abs( mount.second - z );
        if( cell.roof && separation < distance ) {
            column = mount.second;
            distance = separation;
        }
    }
    const auto support = profile.cells.find( { x, column } );
    return support != profile.cells.end() && support->second.roof && !support->second.broken_roof;
}

std::pair<int, int> cabin_roof_columns( const silhouette &shape, int x )
{
    auto columns = shape.rows.at( x );
    if( shape.heavy_truck || shape.wooden_wagon || shape.rail_cabin || shape.aircraft ) {
        const auto roof = shape.native_roof_rows.find( x );
        if( roof != shape.native_roof_rows.end() ) {
            return { std::clamp( roof->second.first, columns.first, columns.second ),
                     std::clamp( roof->second.second, columns.first, columns.second ) };
        }
    }
    // Compact vans and the cab ahead of a box body mount their eaves on
    // the inner roof columns. The box and tall passenger bodies use full rows.
    if( columns.second - columns.first >= 2 &&
        ( shape.z_max - shape.z_min == 3 || ( shape.cargo_bulkhead && x > *shape.cargo_bulkhead ) ) ) {
        ++columns.first;
        --columns.second;
    }
    return columns;
}

bool cabin_roof_supports( const shell_profile &profile, const silhouette &shape, int x, int z )
{
    if( shape.roof_rise <= 0.f ) {
        // A wider rear roof must not detach the pillars of a narrower cab.
        const auto row = shape.native_roof_rows.find( x );
        if( row == shape.native_roof_rows.end() ) {
            return false;
        }
        const auto [lo, hi] = row->second;
        const int column = std::clamp( z, lo, hi );
        const auto it = profile.cells.find( {x, column} );
        return std::abs( column - z ) <= 1 && it != profile.cells.end() &&
               it->second.roof && !it->second.broken_roof;
    }
    if( !shape.rows.count( x ) ) {
        return false;
    }
    const auto [lo, hi] = cabin_roof_columns( shape, x );
    const auto it = profile.cells.find( { x, std::clamp( z, lo, hi ) } );
    return it != profile.cells.end() && it->second.roof && !it->second.broken_roof;
}

bool has_visual_side_glass( const shell_profile &profile,
                            const silhouette &shape, int x, int z )
{
    const auto it = profile.cells.find( {x,z} );
    if( it == profile.cells.end() || !cabin_roof_supports( profile, shape, x, z ) || it->second.door_open ||
        it->second.door_broken || it->second.window_broken ||
        it->second.broken_frame || it->second.body_broken ) {
        return false;
    }
    if( it->second.glazing || it->second.window ) {
        return true; // actual intact native CDDA glass
    }
    if( shape.roof_rise > 0.f ) {
        // Compact vans reuse the car halfboard art for glazed waist panels.
        // A full board and an explicitly opaque door keep their solid skins.
        return shape.z_max - shape.z_min == 3 && shape.front_glass_row && it->second.halfboard &&
               !it->second.door && x >= shape.roof_x_min && x <= shape.roof_x_max;
    }
    // In original 0.I compact car JSON the door and halfboard do NOT have
    // WINDOW, despite the native 2D tiles depicting car-side glazing.
    // For a real sealed cabin with an intact forward windshield, infer
    // translucent visual-only glazing. It has zero simulation/collision
    // effect and never replaces an explicitly broken native window.
    return shape.front_glass_row && x >= shape.roof_x_min &&
           x <= shape.roof_x_max && ( it->second.door || it->second.halfboard );
}

bool native_door_open( const shell_profile &profile, int x, int z )
{
    const auto it = profile.cells.find( {x,z} );
    return it != profile.cells.end() && it->second.door && it->second.door_open;
}

bool wheel_at( const shell_profile &profile, int x, int z )
{
    const auto it = profile.cells.find( {x,z} );
    return it != profile.cells.end() && it->second.wheel;
}

bool has_native_side_skin( const shell_profile &profile, int x, int z )
{
    const auto it = profile.cells.find( {x,z} );
    return it != profile.cells.end() &&
           ( it->second.body || it->second.door ||
             it->second.window || it->second.roof );
}

using glass_quad = std::array<point3, 4>;
constexpr float cabin_belt = .82f;

std::optional<glass_quad> end_glass_geometry( const vehicle_view &v, const shell_profile &profile,
        const silhouette &shape, int row, int column, bool front )
{
    const int roof_row = front ? shape.roof_x_max : shape.roof_x_min;
    const auto [lo, hi] = shape.rows.at( row );
    const bool cab_over = front && row == roof_row;
    if( column < lo || column > hi ||
        ( !cab_over && !cabin_roof_supports( profile, shape, roof_row, column ) ) ) {
        return std::nullopt;
    }
    const float left = native_side_at_row( v, shape, row, false );
    const float right = native_side_at_row( v, shape, row, true );
    const float roof_left = native_roof_edge_at_row( v, profile, shape, roof_row, false );
    const float roof_right = native_roof_edge_at_row( v, profile, shape, roof_row, true );
    const float z = column - v.pivot_y;
    const float low_l = std::max( left + .08f, z - .50f );
    const float low_r = std::min( right - .08f, z + .50f );
    const auto roof_z = [&]( float edge ) {
        return roof_left + ( roof_right - roof_left ) * ( edge - left - .08f ) /
               ( right - left - .16f );
    };
    const float roof_x = roof_row - v.pivot_x + ( front ? .46f : -.46f );
    const bool short_deck = shape.body_type == silhouette::shape::sedan ||
                            shape.body_type == silhouette::shape::hatchback;
    const float edge_x = row - v.pivot_x + ( front ? .50f : -.46f );
    const float base_x = front ? edge_x :
                         short_deck ? std::max( edge_x, roof_x - .74f ) : edge_x;
    const float base_y = front ? 1.02f : .95f;
    const float upper = 1.365f + shape.rise_at( roof_row );
    return glass_quad{ { {base_x, base_y, low_l}, {base_x, base_y, low_r},
                         {roof_x, upper, roof_z( low_r )}, {roof_x, upper, roof_z( low_l )} } };
}

std::optional<glass_quad> end_glass( const vehicle_view &v, const shell_profile &profile,
                                   const silhouette &shape, const part_view &part )
{
    if( part.open || part.broken || native_door_open( profile, part.mount_x, part.mount_y ) ) {
        return std::nullopt;
    }
    const bool front = shape.front_glass_row == part.mount_x &&
                       part.kind == role::window && part.id.find( "windshield" ) != std::string::npos;
    const bool rear = shape.rear_glass_row == part.mount_x &&
                      ( part.kind == role::window || ( part.kind == role::door && part.glazed_door ) );
    if( !front && !rear ) {
        return std::nullopt;
    }
    return end_glass_geometry( v, profile, shape, part.mount_x, part.mount_y, front );
}

struct end_glass_run {
    int row;
    int first;
    int last;
    glass_quad pane;
};

std::vector<end_glass_run> end_glass_runs( const vehicle_view &v, const shell_profile &profile,
        const silhouette &shape )
{
    std::map<shell_profile::key, glass_quad> tiles;
    for( const part_view &part : v.parts ) {
        if( const auto pane = end_glass( v, profile, shape, part ) ) {
            tiles.try_emplace( shell_profile::key{ part.mount_x, part.mount_y }, *pane );
        }
    }
    std::vector<end_glass_run> runs;
    for( const auto &[mount, pane] : tiles ) {
        const auto [row, column] = mount;
        if( !runs.empty() && runs.back().row == row && runs.back().last + 1 == column ) {
            // Adjacent intact panes share the same plane. Start a new run
            // across any missing, broken or opened native mount.
            auto &run = runs.back();
            run.last = column;
            run.pane[1] = pane[1];
            run.pane[2] = pane[2];
        } else {
            runs.push_back( { row, column, column, pane } );
        }
    }
    return runs;
}

std::optional<glass_quad> front_quarter_glass( const vehicle_view &v, const silhouette &shape,
        const end_glass_run &run, bool right )
{
    if( run.row != shape.roof_x_max + 1 ) {
        return std::nullopt;
    }
    const auto &[lo, hi] = shape.rows.at( run.row );
    if( lo == hi || ( right ? run.last != hi : run.first != lo ) ) {
        return std::nullopt;
    }
    // The windshield and the first door pillar enclose a triangular side
    // light. Its edges follow the real outer windshield and cabin sill.
    const point3 sill{ shape.roof_x_max - v.pivot_x + .49f, cabin_belt,
                      native_side_at_row( v, shape, shape.roof_x_max, right ) };
    const point3 &cowl = run.pane[right ? 1 : 0];
    const point3 &roof = run.pane[right ? 2 : 3];
    return right ? glass_quad{ sill, cowl, roof, roof } :
           glass_quad{ sill, roof, roof, cowl };
}

template<typename Box>
void emit_door_handle( const Box &box, float x, float z, float surface, float outward )
{
    constexpr float bottom = .735f;
    constexpr float top = .765f;
    const float face = z + surface * outward;
    const color3 metal{ .31f, .32f, .33f };
    for( float offset : { -.068f, .068f } ) {
        box( x + offset, face + .012f * outward, .036f, .036f, bottom, top, metal );
    }
    box( x, face + .035f * outward, .179f, .025f, bottom, top, metal );
}

bool upright_wall( const part_view *part )
{
    return part && ( part->id == "board" || part->id == "hdboard" ||
                     part->id == "woodboard" || part->id == "clothboard" ||
                     ( part->kind == role::door && !part->glazed_door &&
                       part->id != "door_trunk" && part->id != "hddoor_trunk" ) );
}

bool upright_end_part( const silhouette &shape, const part_view &part )
{
    return shape.roof_rise > 0.f &&
           ( part.mount_x == shape.x_min || part.mount_x == shape.cargo_bulkhead ||
             ( ( shape.cargo_trailer || shape.rail_cabin ) && part.mount_x == shape.x_max ) ) &&
           ( part.kind == role::door || upright_wall( &part ) ||
             ( part.mount_x == shape.x_min && part.kind == role::body &&
               part.id.find( "halfboard" ) != std::string::npos ) );
}

// A single 3D silhouette is generated for the WHOLE native car. The side
// panels follow each longitudinal row of real frame mounts, while long,
// connected surfaces (hood, roof, tailgate) are emitted as a unit. No
// pseudo-3D top-down sprite is used as an upright exterior wall.
template<typename Box, typename Quad, typename Seam, typename Lamp, typename RoofMask>
void emit_closed_silhouette( const vehicle_view &v, const shell_profile &profile,
                             const silhouette &shape, const Box &box,
                             const Quad &quad, const Seam &draw_seam, const Lamp &lamp, const RoofMask &roof_mask )
{
    if( !shape.usable ) {
        return;
    }
    const color3 paint = profile.paint;
    const color3 dark{ paint[0] * .40f, paint[1] * .40f, paint[2] * .40f };
    const color3 edges{ paint[0] * .66f, paint[1] * .66f, paint[2] * .66f };
    const float front = shape.x_max + .49f - v.pivot_x;
    const float rear = shape.x_min - .49f - v.pivot_x;
    const float front_left = native_side_at_row( v, shape, shape.x_max, false );
    const float front_right = native_side_at_row( v, shape, shape.x_max, true );
    const float rear_left = native_side_at_row( v, shape, shape.x_min, false );
    const float rear_right = native_side_at_row( v, shape, shape.x_min, true );
    constexpr float belt = cabin_belt;
    constexpr float halfboard_top = .59f;
    constexpr float roof_y = 1.42f;
    constexpr float roof_side_y = 1.36f;
    const bool road_body = !shape.aircraft && !shape.rail_cabin && !shape.wooden_wagon &&
                           !shape.cargo_trailer && !profile.centerline_motorcycle_cabin &&
                           std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::wheel && p.id.find( "rail_wheel" ) != 0 &&
               p.id != "wheel_wood" && p.id != "wheel_wood_b";
    } );
    const bool closed_tail = road_body && shape.roof_rise == 0.f &&
                             shape.body_type != silhouette::shape::pickup &&
                             shape.rear_glass_row.has_value();
    const bool road_engine = road_body && std::any_of( v.parts.begin(), v.parts.end(),
    []( const part_view &p ) {
        return p.kind == role::engine && !p.broken;
    } );

    // Each original mounted frame row contributes only ONE chassis section.
    // The old engine/cargo/roof/door cube stacks were visually independent.
    for( const auto &[ix, span] : shape.rows ) {
        const float x = ix - v.pivot_x;
        const float z_left = span.first - .46f - v.pivot_y;
        const float z_right = span.second + .46f - v.pivot_y;
        const float mid = ( z_left + z_right ) * .5f;
        // Adjacent 1-tile chassis rows overlap by 0.02 units to avoid
        // z-fighting/gaps after perspective projection and rotation.
        box( x, mid, 1.02f, z_right - z_left, .28f, .35f, dark );
        // Side skins are clipped at each real native side segment, leaving
        // openings where an actually present door is opened or a wheel well
        // exists. They never form a platform across empty mount rows.
        for( int side = 0; side < 2; ++side ) {
            const int native_z = side == 0 ? span.first : span.second;
            const float skin_z = side == 0 ? z_left : z_right;
            const float outside = side == 0 ? -.01f : .01f;
            const auto cell = profile.cells.find( {ix,native_z} );
            const bool body = has_native_side_skin( profile, ix, native_z );
            const auto *panel = cell == profile.cells.end() ? nullptr :
                                cell->second.door_art ? cell->second.door_art : cell->second.body_art;
            const auto *plating = cell == profile.cells.end() ? nullptr : cell->second.armor_art;
            const color3 panel_paint = plating && !plating->broken && panel &&
                                       panel->kind != role::door ?
                                       worn_coating( part_paint( plating, part_paint( panel, paint ) ), plating ) :
                                       worn_coating( part_paint( panel, paint ), panel );
            const color3 panel_edges = shade_paint( panel_paint, .66f );
            const bool native_frame = cell != profile.cells.end() &&
                                      cell->second.frame && !cell->second.broken_frame;
            if( native_frame && !wheel_at( profile, ix, native_z ) ) {
                // The real frame rails survive an open door. These short
                // rocker beams connect the continuous lower chassis without
                // filling the side-window aperture or sealing a wheel arch.
                cabin_frame_beam( quad, {x - .49f, .31f, skin_z},
                                  {x + .49f, .31f, skin_z}, .085f, edges );
            }
            if( native_door_open( profile, ix, native_z ) ) {
                // The door leaf is animated independently around its native
                // hinge. Leaving a bright red CLOSED slab here blocked it.
                continue;
            }
            const bool weak_skin = cell != profile.cells.end() &&
                                   ( cell->second.door_broken || cell->second.body_broken );
            const bool halfboard = cell != profile.cells.end() && cell->second.halfboard;
            const bool forebody = ix > shape.roof_x_max;
            if( !body && !native_frame ) {
                continue;
            }
            if( weak_skin ) {
                // Demolished panels are visibly missing; a narrow lower sill
                // is not permission to synthesize the original intact wall.
                box( x, skin_z, .62f, .060f, .31f, .43f, panel_edges );
                if( panel && road_body ) {
                    const float sign = side == 0 ? -1.f : 1.f;
                    const float zz = skin_z + sign * .031f;
                    // Surviving bent sheet, not a solid replacement panel.
                    const point3 a{x - .30f, .43f, zz};
                    const point3 b{x - .12f, .54f, zz - sign * .065f};
                    const point3 c{x + .04f, .43f, zz};
                    const point3 d{x + .18f, .49f, zz + sign * .025f};
                    const point3 e{x + .30f, .43f, zz};
                    if( side == 1 ) {
                        quad( a, c, b, b, panel_paint );
                        quad( c, e, d, d, panel_edges );
                    } else {
                        quad( a, b, c, c, panel_paint );
                        quad( c, d, e, e, panel_edges );
                    }
                }
            } else if( body && wheel_at( profile, ix, native_z ) ) {
                // Open wheel arch, with only a short sheet above the tire.
                box( x, skin_z, .99f, .060f, .68f, .86f, panel_paint );
                box( x - .45f, skin_z, .07f, .065f, .34f, .71f, panel_paint );
                box( x + .45f, skin_z, .07f, .065f, .34f, .71f, panel_paint );
                box( x, skin_z - ( side == 0 ? -.24f : .24f ), .99f, .055f, .33f, .73f,
                     { .19f, .20f, .21f } );
            } else if( halfboard ) {
                // Continue the waist below the glass, but keep open cargo beds low.
                const bool waist = closed_tail || profile.centerline_motorcycle_cabin ||
                                   shape.roof_rise > 0.f || has_visual_side_glass( profile, shape, ix, native_z );
                const float top = forebody ? .85f : waist ? belt : halfboard_top;
                box( x, skin_z, 1.005f, .072f, .31f, top, panel_paint );
                box( x, skin_z, 1.005f, .074f,
                        top - .045f, top, panel_edges );
            } else if( body ) {
                // Real closed lower side skin, below the window opening.
                const float top = forebody ? .91f : belt;
                const float wear = panel_wear( panel );
                if( road_body && panel && wear > .28f ) {
                    // Keep the perimeter joined to neighboring panels while
                    // recessing the central skin. Mount-derived asymmetry is
                    // deterministic, including when a vehicle is rotated.
                    const float sign = side == 0 ? -1.f : 1.f;
                    const float surface = skin_z + sign * .036f;
                    const float shift = ( ( ix + native_z ) % 2 == 0 ? .085f : -.085f );
                    const point3 center{x + shift, .31f + ( top - .31f ) * .53f,
                                        surface - sign * (.045f + .15f * wear)};
                    const std::array<point3, 4> corners{{
                        {x - .5025f, .31f, surface}, {x + .5025f, .31f, surface},
                        {x + .5025f, top, surface}, {x - .5025f, top, surface}
                    }};
                    for( int i = 0; i < 4; ++i ) {
                        const auto &a = corners[i];
                        const auto &b = corners[( i + 1 ) % 4];
                        const color3 tone = shade_paint( panel_paint, i == 0 ? .80f : 1.f );
                        if( side == 1 ) {
                            quad( a, b, center, center, tone );
                        } else {
                            quad( b, a, center, center, tone );
                        }
                    }
                    box( x, skin_z - sign * .185f, 1.005f, .022f, .31f, top, panel_edges );
                } else {
                    box( x, skin_z, 1.005f, .072f, .31f, top, panel_paint );
                }
            } else {
                // A centreline motorcycle's front native frame cells
                // hold WIND­SHIELD and headlights, not halfboards; an
                // extremely low .44 sill left the base of the A pillar
                // unattached to the front fairing. The visual front
                // fender should end near the bonnet, not at the floor.
                const float top = profile.centerline_motorcycle_cabin &&
                                  ix > shape.roof_x_max ? .88f : .44f;
                box( x, skin_z, 1.01f, .068f, .29f, top, edges );
            }
            // Fine trim follows a real surviving skin segment; no trim
            // bridges a missing panel, open door or empty wheel aperture.
            if( road_body && native_frame && !weak_skin && !wheel_at( profile, ix, native_z ) &&
                ( body || ( cell != profile.cells.end() && cell->second.window ) ) ) {
                const float sign = side ? 1.f : -1.f;
                // Fold the lower rocker back into the floor. Keep the dark
                // insert below the moving door and clear of the tire.
                const float outer = skin_z + sign * .048f;
                const float inner = skin_z - sign * .045f;
                const float a = x - sign * .50f, b = x + sign * .50f;
                quad( {a, .265f, inner}, {b, .265f, inner}, {b, .35f, outer}, {a, .35f, outer},
                      panel_edges );
                box( x, outer, 1.f, .045f, .35f, .382f, panel_edges );
            }
            if( road_body && body && panel && !panel->broken && !weak_skin && !panel->open &&
                panel_wear( panel ) <= .28f ) {
                const float z = skin_z + ( side == 0 ? -.047f : .047f );
                const color3 trim = shade_paint( panel_paint, .64f );
                if( wheel_at( profile, ix, native_z ) ) {
                    for( int arc = 0; arc < 6; ++arc ) {
                        const float a = pi * arc / 6.f;
                        const float b = pi * ( arc + 1 ) / 6.f;
                        draw_seam( {x + .47f * std::cos( a ), .34f + .36f * std::sin( a ), z},
                                   {x + .47f * std::cos( b ), .34f + .36f * std::sin( b ), z}, trim );
                    }
                } else {
                    box( x, z, .91f, .024f, .51f, .543f, trim );
                }
            }
            if( road_body && panel && !weak_skin && !panel->open && panel_wear( panel ) > .42f &&
                !wheel_at( profile, ix, native_z ) ) {
                // Small exposed metal/oxidation marks; visual wear proxy
                // based on HP, not an invented rust or fire simulation.
                const float sign = side == 0 ? -1.f : 1.f;
                const float zz = skin_z + sign * .040f;
                const color3 chip{ .35f, .20f, .115f };
                box( x - .40f, zz, .11f, .008f, .34f, .38f, chip );
                box( x + .40f, zz, .09f, .008f, .36f, .395f, chip );
            }
            if( cell != profile.cells.end() && cell->second.door && !weak_skin ) {
                const float door_top = belt;
                draw_seam( { x - .495f, .34f, skin_z + outside },
                      { x - .495f, door_top, skin_z + outside }, dark );
                draw_seam( { x + .495f, .34f, skin_z + outside },
                      { x + .495f, door_top, skin_z + outside }, dark );
                draw_seam( { x - .48f, door_top, skin_z + outside },
                      { x + .48f, door_top, skin_z + outside }, edges );
                const bool sliding = panel && panel->id == "door_sliding" && shape.rise_at( ix ) > 0.f;
                emit_door_handle( box, x + ( sliding && side == 0 ? .23f : -.23f ), skin_z,
                                  .036f, side == 0 ? -1.f : 1.f );
            }
        }
    }

    // V11 narrow two-wheel cabin: the two native wheels occupy the
    // MIDDLE of the 3-tile shell (Y=0). Without an enclosed wheel bay
    // they visibly protrude through the cabin floor when viewed from the
    // side. A low painted fairing covers only their *upper* semicircles,
    // preserving the actual round tire BELOW the car and its wheel mount.
    // Unlike a full red cab panel it never rises into the side glazing.
    if( profile.centerline_motorcycle_cabin ) {
        for( const part_view &part : v.parts ) {
            if( part.kind != role::wheel ) {
                continue;
            }
            const float wx = float( part.mount_x - v.pivot_x );
            const float wz = float( part.mount_y - v.pivot_y );
            const float top = part.broken ? .62f : .78f;
            box( wx, wz, .94f, .88f, .34f, top, paint );
            // Compact cover side seams; mark the wheel well without a
            // solid fake body wall crossing the whole passenger bay.
            for( float side : { -.445f, .445f } ) {
                cabin_frame_beam( quad, { wx - .43f, .36f, wz + side },
                                  { wx + .43f, .36f, wz + side },
                                  .052f, dark );
            }
        }
    }

    if( shape.roof_rise > 0.f ) {
        // Close only real bulkhead and rear panel mounts. A shutter or opaque
        // back door replaces its own span and can open without leaving a wall.
        for( const auto &[mount, cell] : profile.cells ) {
            const auto [ix, iz] = mount;
            const bool rear_row = ix == shape.x_min;
            const bool trailer_front = ( shape.cargo_trailer || shape.rail_cabin ) && ix == shape.x_max;
            if( ( !rear_row && !trailer_front && ix != shape.cargo_bulkhead ) ||
                !shape.rows.count( ix ) ||
                !cell.frame ) {
                continue;
            }
            const part_view *panel = cell.door_art ? cell.door_art : cell.body_art;
            const bool rear_window = rear_row && cell.window;
            if( ( !panel || !upright_end_part( shape, *panel ) ) && !rear_window ) {
                continue;
            }
            if( cell.door_open ) {
                continue;
            }
            const float x = ix - v.pivot_x + ( trailer_front ? .46f : -.46f );
            const float z = iz - v.pivot_y;
            const float rise = shape.rise_at( rear_row || trailer_front ? ix : ix - 1 );
            const bool lay_back = rear_row && ix + 1 == shape.roof_x_min &&
                                  cabin_roof_supports( profile, shape, ix + 1, iz );
            const bool solid = !rear_window && upright_wall( panel );
            const float top = ( cell.door_broken || cell.body_broken ) ? .49f :
                              !solid || lay_back ? .955f : 1.39f + rise;
            const color3 coating = part_paint( panel, paint );
            box( x, z, .08f, .998f, .35f, top, coating );
            if( solid && lay_back && top > .90f ) {
                quad( { x, top, z + .499f }, { x, top, z - .499f },
                      { x + 1.f, 1.375f + rise, z - .499f },
                      { x + 1.f, 1.375f + rise, z + .499f }, coating );
            }
            if( lay_back && cell.halfboard && !cell.body_broken ) {
                const auto [lo, hi] = shape.rows.at( ix );
                if( iz == lo || iz == hi ) {
                    const bool right = iz == hi;
                    const float outside = native_side_at_row( v, shape, ix, right );
                    const float inside = native_roof_edge_at_row( v, profile, shape, ix + 1, right );
                    const point3 a{ x, belt, outside };
                    const point3 b{ x + .96f, belt, outside };
                    const point3 c{ x + 1.f, 1.375f + rise, inside };
                    const point3 d{ x, top, outside };
                    if( right ) {
                        quad( a, b, c, d, coating );
                    } else {
                        quad( d, c, b, a, coating );
                    }
                }
            }
            if( cell.door && !cell.door_broken ) {
                if( panel->id == "door_shutter" ) {
                    for( float y = .49f; y < top - .06f; y += .145f ) {
                        box( x - .044f, z, .015f, .94f, y, y + .017f, edges );
                    }
                }
                if( iz != shape.rows.at( ix ).second ) {
                    box( x - .042f, z + .49f, .025f, .022f, .36f, top, edges );
                }
                box( x - .067f, z, .060f, .16f, .72f, .75f, edges );
            }
        }
    }

    // End decks are tiled by real fitted bodywork. A missing hood, a
    // raised hatch or a missing frame row leaves that section exposed.
    for( const auto &[mount, cell] : profile.cells ) {
        const auto [ix, iz] = mount;
        if( !shape.rows.count( ix ) || ( ix >= shape.roof_x_min && ix <= shape.roof_x_max ) ) {
            continue;
        }
        const auto *panel = cell.door_art ? cell.door_art : cell.body_art;
        if( !panel || panel->broken || panel->open || upright_end_part( shape, *panel ) ) {
            continue;
        }
        const float x = ix - v.pivot_x;
        const float z = iz - v.pivot_y;
        const bool nose = ix > shape.roof_x_max;
        // A cutting wheel is a tool mount, not a continuation of the bonnet.
        const bool tool_ahead = nose && ix + 1 == shape.x_max &&
                                std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
            return p.mount_x == ix + 1 && p.id == "rockwheel";
        } );
        const bool end = ix == ( nose ? shape.x_max : shape.x_min ) || tool_ahead;
        const auto height = [&]( float edge ) {
            if( nose ) {
                const float start = shape.front_glass_row.value_or( shape.roof_x_max ) + .50f - v.pivot_x;
                const float fraction = std::clamp( ( edge - start ) /
                                                   std::max( .5f, front - start ), 0.f, 1.f );
                return ( shape.front_glass_row ? 1.02f : .90f ) - .17f * fraction;
            }
            const float length = std::max( 1.f, shape.roof_x_min - v.pivot_x - .50f - rear );
            return .81f + .14f * std::clamp( ( edge - rear ) / length, 0.f, 1.f );
        };
        const color3 coating = worn_coating( part_paint( panel, paint ), panel );
        if( !cell.halfboard || nose || closed_tail ) {
            const std::array<point3, 4> corners{{
                {x - .50f, height( x - .50f ), z - .50f},
                {x - .50f, height( x - .50f ), z + .50f},
                {x + .50f, height( x + .50f ), z + .50f},
                {x + .50f, height( x + .50f ), z - .50f}
            }};
            if( road_body && panel_wear( panel ) > .28f ) {
                const point3 dent{x + .08f, height( x ) - .18f * panel_wear( panel ), z - .05f};
                for( int i = 0; i < 4; ++i ) {
                    quad( corners[i], corners[( i + 1 ) % 4], dent, dent,
                          shade_paint( coating, i == 0 ? .82f : 1.f ) );
                }
            } else {
                quad( corners[0], corners[1], corners[2], corners[3], coating );
            }
        }
        const auto &[lo, hi] = shape.rows.at( ix );
        if( nose || closed_tail ) {
            // Wrap the deck skin down to the mounted side panel at either
            // edge. Interior hood tiles need only their horizontal skin.
            for( const bool right : { false, true } ) {
                if( iz != ( right ? hi : lo ) ) {
                    continue;
                }
                const float side_z = native_side_at_row( v, shape, ix, right );
                const float outer_z = z + ( right ? .50f : -.50f );
                const float a = x + ( right ? -.50f : .50f );
                const float b = x + ( right ? .50f : -.50f );
                quad( {a, belt, side_z}, {b, belt, side_z},
                      {b, height( b ), outer_z}, {a, height( a ), outer_z}, coating );
            }
        }
        if( !nose && end && cell.halfboard && panel->kind == role::body && ( iz == lo || iz == hi ) &&
                   hi - lo >= 2 && shape.body_type == silhouette::shape::wagon && shape.roof_rise <= 0.f &&
                   ix + 1 == shape.roof_x_min && shape.rows.count( ix + 1 ) ) {
            const bool right = iz == hi;
            const int hatch_column = iz + ( right ? -1 : 1 );
            const auto &hatch = profile.cells.at( { ix, hatch_column } );
            const auto [cabin_lo, cabin_hi] = shape.rows.at( ix + 1 );
            if( hatch.door_art && hatch.door_art->glazed_door &&
                cabin_roof_supports( profile, shape, ix + 1, right ? cabin_hi : cabin_lo ) ) {
                // The fixed quarter panel wraps around the rear glass edge.
                // Use the closed glass outline even while the hatch moves.
                if( const auto glass = end_glass_geometry( v, profile, shape, ix, hatch_column, false ) ) {
                    const point3 &glass_bottom = ( *glass )[right ? 1 : 0];
                    const point3 &glass_top = ( *glass )[right ? 2 : 3];
                    const float pillar_x = x + .51f;
                    const point3 outer_sill{ rear, height( rear), native_side_at_row( v, shape, ix, right ) };
                    const point3 inner_sill{ glass_bottom.x, height( glass_bottom.x ), glass_bottom.z };
                    const point3 pillar_sill{ pillar_x, belt, native_side_at_row( v, shape, ix + 1, right ) };
                    const point3 pillar_top{ pillar_x, roof_side_y,
                                             native_roof_edge_at_row( v, profile, shape, ix + 1, right ) };
                    const auto quarter = [&]( const point3 &a, const point3 &b,
                    const point3 &c, const point3 &d ) {
                        if( right ) {
                            quad( a, b, c, d, coating );
                        } else {
                            quad( d, c, b, a, coating );
                        }
                    };
                    quarter( outer_sill, pillar_sill, pillar_top, pillar_top );
                    quarter( outer_sill, pillar_top, glass_top, glass_bottom );
                    quarter( outer_sill, glass_bottom, inner_sill, inner_sill );
                }
            }
        }
        if( end ) {
            const float cap = nose ? x + .49f : rear;
            box( cap, z, .12f, 1.f, .35f, height( cap ), coating );
            box( cap + ( nose ? .035f : -.035f ), z, .10f, 1.f, .32f, .47f, dark );
            if( road_body ) {
                // These are cosmetic features on the installed end panel,
                // not additional native vehicle parts or collision surfaces.
                const auto span = shape.rows.at( ix );
                const int center = ( span.first + span.second ) / 2;
                const bool center_panel = iz == center;
                const bool lamp_here = std::any_of( v.parts.begin(), v.parts.end(),
                [&]( const part_view &p ) {
                    return p.kind == role::light && p.mount_x == ix && p.mount_y == iz;
                } );
                const float sign = nose ? 1.f : -1.f;
                if( nose && road_engine && !lamp_here ) {
                    const color3 grille{ .12f, .13f, .14f };
                    box( cap + .068f, z, .026f, .75f, .49f, .69f, grille );
                    for( int i = 0; i < 4; ++i ) {
                        const float y = .51f + i * .048f;
                        box( cap + .085f, z, .021f, .71f, y, y + .015f,
                             shade_paint( coating, .57f ) );
                    }
                }
                if( center_panel && !lamp_here && !nose ) {
                    box( cap + sign * .068f, z, .025f, .38f, .48f, .61f, dark );
                    box( cap + sign * .086f, z, .018f, .32f, .497f, .593f,
                         shade_paint( coating, .85f ) );
                }
                box( cap + sign * .087f, z, .035f, .90f, .36f, .39f,
                     shade_paint( coating, .65f ) );
            }
        }
    }

    // Short noses carry the windshield directly on the last frame row.
    // Close the space below it one fitted mount at a time, including the
    // steel corner plates of locomotive cabs. Never cover an open hatch.
    if( shape.front_glass_row == shape.x_max &&
        shape.rows.count( shape.x_max ) ) {
        const auto &span = shape.rows.at( shape.x_max );
        for( int z = span.first; z <= span.second; ++z ) {
            const auto &c = profile.cells.at( {shape.x_max, z} );
            if( !c.frame || c.broken_frame || c.door || c.body_broken ||
                ( !c.window && !( shape.rail_cabin && c.steel_plate ) ) ) {
                continue;
            }
            const float zz = z - v.pivot_y;
            const float height = c.window ? .83f : 1.02f;
            box( front - .035f, zz, .105f, 1.f, .32f, height, paint );
            box( front + .030f, zz, .073f, 1.f, .335f, .455f, dark );
            if( z != span.first && z != span.second && road_engine ) {
                box( front + .029f, zz, .028f, .93f, .52f, .70f, dark );
                for( const float y : { .55f, .61f, .67f } ) {
                    box( front + .049f, zz, .020f, .91f, y, y + .012f, edges );
                }
            }
        }
    }

    // Native lights are embedded into the bumper. Do not additionally
    // draw every headlight as a full independent beige crate.
    for( const part_view &part : v.parts ) {
        if( part.kind != role::light ) {
            continue;
        }
        const bool tail = part.id.find( "tail" ) != std::string::npos ||
                          part.id.find( "brake" ) != std::string::npos;
        const bool head = part.id.find( "head" ) != std::string::npos;
        if( ( !head && !tail ) || !shape.rows.count( part.mount_x ) ||
            part.mount_x != ( tail ? shape.x_min : shape.x_max ) ) {
            continue; // indicators/flashers are handled separately later
        }
        const float lamp_left = tail ? rear_left : front_left;
        const float lamp_right = tail ? rear_right : front_right;
        const float z = std::clamp( float( part.mount_y - v.pivot_y ),
                                    lamp_left + .28f, lamp_right - .28f );
        // Two-wheel cabin has real paired headlights, but each should
        // resemble a flush lamp, not a 0.32-wide beige cardboard crate.
        const bool bike_cabin = profile.centerline_motorcycle_cabin;
        const float cap = tail ? rear : front;
        const float sign = tail ? -1.f : 1.f;
        box( cap + sign * .060f, z, .070f, bike_cabin ? .29f : .42f,
             .575f, bike_cabin ? .755f : .805f, dark );
        if( !part.broken && !bike_cabin ) {
            box( cap + sign * .097f, z + ( z < ( lamp_left + lamp_right ) * .5f ? -.18f : .18f ),
                 .014f, .055f, .61f, .76f, { .92f, .46f, .085f } );
        }
        lamp( part, cap + sign * .088f, z, .037f,
              bike_cabin ? .23f : .32f, bike_cabin ? .60f : .62f, bike_cabin ? .73f : .78f );
    }

    // V7: Derive each intact roof surface from the *actual* (X,Z) tiles.
    // V5/V6 created a full-width slab if ANY roof tile survived in each
    // longitudinal row, inadvertently covering roof holes and a damaged
    // sunroof with a pristine floating rectangle. Merge contiguous X
    // runs independently per native Z column, preserving real missing
    // roof modules while leaving no cracks between installed tiles.
    struct roof_tile_span {
        int x;
        color3 paint;
    };
    std::map<int, std::vector<roof_tile_span>> roof_columns;
    for( const auto &[mount, cell] : profile.cells ) {
        if( !cell.roof || cell.broken_roof || !shape.rows.count( mount.first ) ) {
            continue;
        }
        roof_columns[mount.second].push_back( { mount.first, part_paint( cell.roof_art, paint ) } );
    }
    roof_mask( true );
    for( const auto &column : roof_columns ) {
        const int native_z = column.first;
        const auto &xs = column.second;
        const auto columns = [&]( int x ) {
            return shape.roof_rise > 0.f ? cabin_roof_columns( shape, x ) : shape.native_roof_rows.at( x );
        };
        const auto bounds = [&]( int x ) {
            const auto [lo, hi] = columns( x );
            return std::make_pair( native_z == lo ? native_roof_edge_at_row( v, profile, shape, x, false ) :
                                   native_z - .50f - v.pivot_y,
                                   native_z == hi ? native_roof_edge_at_row( v, profile, shape, x, true ) :
                                   native_z + .50f - v.pivot_y );
        };
        const auto roof_run = [&]( int lo, int hi, const color3 &roof_paint ) {
            const float rise = shape.rise_at( lo );
            const auto [z0, z1] = bounds( lo );
            const auto [left, right] = columns( lo );
            const float x0 = lo - .50f - v.pivot_x;
            const float x1 = hi + .50f - v.pivot_x;
            const float center_x = ( x0 + x1 ) * .5f;
            const float center_z = ( z0 + z1 ) * .5f;
            box( center_x, center_z, x1 - x0, z1 - z0, 1.365f + rise, roof_y + rise, roof_paint );
            if( native_z == left ) {
                box( center_x, z0 + .038f, x1 - x0, .076f,
                     1.30f + rise, 1.40f + rise, edges );
            }
            if( native_z == right ) {
                box( center_x, z1 - .038f, x1 - x0, .076f,
                     1.30f + rise, 1.40f + rise, edges );
            }
            // Solid front/rear roof header members are restricted to the
            // ACTUAL intact native roof run. A missing roof tile is never
            // bridged by a fictitious full-width crossbar.
            if( lo == shape.roof_x_min ) {
                cabin_frame_beam( quad, {x0 + .04f, 1.355f + rise, z0},
                                  {x0 + .04f, 1.355f + rise, z1}, .10f, edges );
            }
            if( hi == shape.roof_x_max ) {
                cabin_frame_beam( quad, {x1 - .04f, 1.365f + rise, z0},
                                  {x1 - .04f, 1.365f + rise, z1}, .064f, edges );
            }
        };
        int run_start = xs.front().x;
        int run_end = run_start;
        color3 roof_paint = xs.front().paint;
        for( size_t i = 1; i < xs.size(); ++i ) {
            const auto &[x, color] = xs[i];
            if( x == run_end + 1 && color == roof_paint &&
                shape.rise_at( x ) == shape.rise_at( run_start ) && bounds( x ) == bounds( run_start ) ) {
                run_end = x;
            } else {
                roof_run( run_start, run_end, roof_paint );
                run_start = run_end = x;
                roof_paint = color;
            }
        }
        roof_run( run_start, run_end, roof_paint );
    }

    roof_mask( false );

    // For each cabin row, the upper greenhouse joins the shoulder line to
    // an inward-sloping roof edge. Glazed native sides remain open in the
    // opaque pass; alpha glass is supplied in draw_closed_silhouette_glass.
    for( int ix = shape.roof_x_min; ix <= shape.roof_x_max; ++ix ) {
        const float x0 = ix - .49f - v.pivot_x;
        const float x1 = ix + .49f - v.pivot_x;
        const auto row = shape.rows.find( ix );
        if( row == shape.rows.end() ) {
            continue;
        }
        for( int side = 0; side < 2; ++side ) {
            const int native_z = side == 0 ? row->second.first : row->second.second;
            const float outside = native_side_at_row( v, shape, ix, side == 1 );
            const float inside = native_roof_edge_at_row( v, profile, shape, ix, side == 1 );
            const auto cell = profile.cells.find( {ix,native_z} );
            const bool frame_present = cell != profile.cells.end() &&
                                       ( ( cell->second.frame && !cell->second.broken_frame ) ||
                                         ( cell->second.roof && !cell->second.broken_roof ) ||
                                         ( cell->second.door && !cell->second.door_broken ) ||
                                         ( cell->second.halfboard && !cell->second.body_broken ) ||
                                         ( cell->second.window && !cell->second.window_broken ) );
            // This roof row must really have an intact roof mount;
            // a damaged/missing roof must never be repaired cosmetically.
            if( !frame_present || !cabin_roof_supports( profile, shape, ix, native_z ) ) {
                continue;
            }
            const auto &layout = cell->second;
            // Door-owned window rails and posts travel with the leaf.
            // Adjacent intact panels and the actual roof retain their structure.
            if( layout.door_open ) {
                continue;
            }
            const float upper = roof_side_y + shape.rise_at( ix );
            if( shape.roof_rise > 0.f ) {
                const auto *panel = layout.door_art ? layout.door_art : layout.body_art;
                if( upright_wall( panel ) && !layout.window && !panel->open && !panel->broken ) {
                    const color3 coating = part_paint( panel, paint );
                    box( ix - v.pivot_x, ( outside + inside ) * .5f, 1.002f, .073f, belt - .01f,
                         upper + .015f, coating );
                    continue;
                }
                if( !layout.window && !layout.door &&
                    !has_visual_side_glass( profile, shape, ix, native_z ) ) {
                    continue;
                }
            }
            const color3 frame = paint;
            constexpr float post = .092f;
            const point3 low_a{ x0, belt, outside };
            const point3 low_b{ x1, belt, outside };
            const point3 high_a{ x0, upper, inside };
            const point3 high_b{ x1, upper, inside };
            // Real 3D quadrangular window frame, no opaque filled
            // rectangle between lower skin and roof.
            cabin_frame_beam( quad, low_a, high_a, post, frame );
            cabin_frame_beam( quad, low_b, high_b, post, frame );
            cabin_frame_beam( quad, high_a, high_b, .115f, frame );
            cabin_frame_beam( quad, low_a, low_b, .07f, edges );
        }
    }

    for( const end_glass_run &run : end_glass_runs( v, profile, shape ) ) {
        const auto &p = run.pane;
        const bool front = shape.front_glass_row == run.row;
        for( std::size_t i = 0; i < p.size(); ++i ) {
            if( front && i % 2 != 0 ) {
                continue; // the front glass and quarter pane meet without a divider
            }
            cabin_frame_beam( quad, p[i], p[( i + 1 ) % p.size()], i % 2 == 0 ? .07f : .034f, paint );
        }
        if( shape.rail_cabin ) {
            // The sloped cab ends sit between solid corner panels. Only
            // join an edge to its eave when every intervening mount is
            // plated or boarded. Never bridge another pane or a doorway.
            const auto [lo, hi] = shape.rows.at( run.row );
            const int cab = front ? shape.roof_x_max : shape.roof_x_min;
            for( const bool right : { false, true } ) {
                const int edge = right ? hi : lo;
                const int column = right ? run.last : run.first;
                if( edge == column || !cabin_roof_supports( profile, shape, cab, edge ) ) {
                    continue;
                }
                bool solid = true;
                for( int z = edge; z != column; z += right ? -1 : 1 ) {
                    const auto &c = profile.cells.at( {run.row, z} );
                    if( c.window || c.door || c.body_broken || ( !c.body && !c.steel_plate ) ) {
                        solid = false;
                        break;
                    }
                }
                if( !solid ) {
                    continue;
                }
                const point3 &foot = p[right ? 1 : 0];
                const point3 &head = p[right ? 2 : 3];
                const float side = native_side_at_row( v, shape, run.row, right );
                const point3 a{ foot.x, foot.y, side };
                const point3 b{ head.x, head.y, native_roof_edge_at_row( v, profile, shape, cab, right ) };
                const point3 c{ head.x, belt, native_side_at_row( v, shape, cab, right ) };
                const point3 d{ foot.x, belt, side };
                if( right == front ) {
                    quad( foot, a, b, head, paint );
                    quad( c, d, a, b, paint );
                } else {
                    quad( head, b, a, foot, paint );
                    quad( b, a, d, c, paint );
                }
                if( !front ) {
                    box( foot.x, edge - v.pivot_y, .09f, 1.f, .33f, foot.y, paint );
                }
                box( ( foot.x + head.x ) * .5f, side, std::abs( foot.x - head.x ),
                     .07f, .32f, belt, paint );
            }
        }
        if( !front && closed_tail && run.row < shape.roof_x_min && run.row > shape.x_min ) {
            // Bridge the short deck from the boot lid to the rear glazing.
            const float x = run.row - v.pivot_x - .50f;
            const float h = .81f + .14f * ( x - rear ) /
                            std::max( 1.f, shape.roof_x_min - v.pivot_x - .50f - rear );
            quad( {x, h, p[0].z}, {x, h, p[1].z}, p[1], p[0], paint );
            const auto [lo, hi] = shape.rows.at( run.row );
            for( const bool right : { false, true } ) {
                if( right ? run.last != hi : run.first != lo ) {
                    continue;
                }
                const float side = native_side_at_row( v, shape, run.row, right );
                const point3 &base = p[right ? 1 : 0];
                const point3 &top = p[right ? 2 : 3];
                const point3 a{ x, h, side };
                const point3 b{ top.x, belt, side };
                if( right ) {
                    quad( a, b, top, base, paint );
                } else {
                    quad( base, top, b, a, paint );
                }
            }
        }
        if( front ) {
            // Small, static wipers follow the real surviving windshield.
            // They are an exterior cosmetic of that glass, not a gameplay part.
            if( road_body ) {
                const color3 rubber{ .095f, .105f, .115f };
                // Park the blades on the cowl, clear of the transparent area.
                const auto glass_point = [&]( float u, float t ) {
                    return point3{ p[0].x + .038f, p[0].y - .076f + t,
                                   p[0].z + ( p[1].z - p[0].z ) * u };
                };
                const float width = std::abs( p[1].z - p[0].z );
                const int count = width > 1.25f ? 2 : 1;
                for( int i = 0; i < count; ++i ) {
                    const float u = ( i + .5f ) / count;
                    const float step = .16f / count;
                    cabin_frame_beam( quad, glass_point( u - step, -.035f ),
                                      glass_point( u + step, .005f ), .026f, rubber );
                    cabin_frame_beam( quad, glass_point( u - step * 1.5f, 0.f ),
                                      glass_point( u + step * 1.5f, .008f ), .034f, rubber );
                }
            }
            // The real windshield mount carries the cowl that meets the bonnet.
            quad( {p[0].x, belt, p[0].z}, {p[1].x, belt, p[1].z},
                  p[1], p[0], paint );
            for( const bool right : { false, true } ) {
                if( const auto side = front_quarter_glass( v, shape, run, right ) ) {
                    const point3 &sill = ( *side )[0];
                    const point3 &cowl = p[right ? 1 : 0];
                    const point3 bottom{ cowl.x, belt,
                                         native_side_at_row( v, shape, run.row, right ) };
                    quad( sill, right ? bottom : cowl, right ? cowl : bottom, sill, paint );
                }
            }
        }
    }
    for( const part_view &part : v.parts ) {
        if( shape.roof_rise <= 0.f && part.kind == role::door && !part.open && !part.broken && !part.glazed_door &&
            part.mount_x == shape.x_min && shape.rows.count( part.mount_x ) &&
            roof_supports( profile, shape.roof_x_min, part.mount_y ) ) {
            // Tailgate trim attaches only to the installed leaf at that mount.
            const float z = part.mount_y - v.pivot_y;
            const float hinge = ( shape.roof_x_min - v.pivot_x ) - .46f;
            const float sill = part.mount_x - v.pivot_x - .49f;
            quad( {sill, .81f, z - .49f}, {sill, .81f, z + .49f},
                  {hinge, 1.36f, z + .49f}, {hinge, 1.36f, z - .49f}, paint );
        }
    }
}

std::vector<glass_quad> closed_glass_panes( const vehicle_view &v,
        const shell_profile &profile, const silhouette &shape, const point3 &eye )
{
    if( !shape.usable ) {
        return {};
    }
    std::vector<glass_quad> panes;
    for( const end_glass_run &run : end_glass_runs( v, profile, shape ) ) {
        panes.push_back( run.pane );
        for( const bool right : { false, true } ) {
            if( const auto side = front_quarter_glass( v, shape, run, right ) ) {
                panes.push_back( *side );
            }
        }
    }
    for( int ix = shape.roof_x_min; ix <= shape.roof_x_max; ++ix ) {
        const auto row = shape.rows.find( ix );
        if( row == shape.rows.end() ) {
            continue;
        }
        for( int side = 0; side < 2; ++side ) {
            const int native_z = side == 0 ? row->second.first : row->second.second;
            if( !has_visual_side_glass( profile, shape, ix, native_z ) ) {
                continue;
            }
            // The upper frame spans +/- .49 and its pillar is .075:
            // glazing must reach just inside that pillar, not stop at
            // +/- .40 and expose thin air strips at both frame ends.
            const float x0 = ix - .445f - v.pivot_x;
            const float x1 = ix + .445f - v.pivot_x;
            const float outside = native_side_at_row( v, shape, ix, side == 1 );
            const float inside = native_roof_edge_at_row( v, profile, shape, ix, side == 1 );
            const float upper = 1.36f + shape.rise_at( ix );
            // Start just above the native lower door skin (.82), leaving
            // a realistic rubber window seal rather than a see-through gap.
            panes.push_back( { { {x0, .82f, outside}, {x1, .82f, outside},
                                 {x1, upper, inside}, {x0, upper, inside} } } );
        }
    }
    // Panes were previously emitted in a fixed order, even as the car
    // turns and the camera walks around it. Alpha blending is not
    // commutative: the rear glass must be drawn before the front pane
    // when viewed from the front. Sort each real pane by local eye
    // distance so the inside of the vehicle remains readable.
    const auto depth = [&]( const glass_quad &q ) {
        point3 center{};
        for( const point3 &p : q ) {
            center.x += p.x * .25f;
            center.y += p.y * .25f;
            center.z += p.z * .25f;
        }
        const float dx = center.x - eye.x;
        const float dy = center.y - eye.y;
        const float dz = center.z - eye.z;
        return dx * dx + dy * dy + dz * dz;
    };
    std::stable_sort( panes.begin(), panes.end(), [&]( const glass_quad &a,
                      const glass_quad &b ) { return depth( a ) > depth( b ); } );
    return panes;
}

template<typename Sink>
void emit_glass_quad( Sink &sink, const glass_quad &points, const std::array<float, 4> &tint,
                      const std::optional<fp3d_materials::uv_rect> &art = std::nullopt )
{
    sink.textured( art.has_value() );
    sink.color( tint[0], tint[1], tint[2], tint[3] );
    sink.begin( fp3d_geometry::primitive::quads );
    const auto normal = quad_normal( points[0], points[1], points[3] );
    const float length = std::hypot( normal.x, normal.y, normal.z );
    if( length > 0.f ) {
        sink.normal( normal.x / length, normal.y / length, normal.z / length );
    }
    const auto uv = art.value_or( fp3d_materials::uv_rect{ 0, 0, 1, 1 } );
    for( size_t i = 0; i < points.size(); ++i ) {
        if( art ) {
            sink.texcoord( i == 0 || i == 3 ? uv.left : uv.right,
                           i < 2 ? uv.bottom : uv.top );
        }
        sink.point( points[i].x, points[i].y, points[i].z );
    }
    sink.end();
}


#include "fp3d_vehicle_interior.inc"

template<typename Box>
void emit_cabin_seat( const vehicle_view &v, const part_view &part, const cabin::finish &finish,
                      const Box &box )
{
    const float x = float( part.mount_x - v.pivot_x );
    const float z = float( part.mount_y - v.pivot_y );
    const bool leather = part.id.find( "leather" ) != std::string::npos;
    const bool reclining = part.id.find( "reclining" ) != std::string::npos;
    // One modest seat per actual CDDA SEAT mount, viewed through the native
    // cab openings. No top-down 2D seat tile pasted onto the cushion.
    const color3 cloth = cabin::textile( part, leather ? color3{ .35f, .25f, .19f } : finish.lining );
    const color3 shade = shade_paint( cloth, .64f );
    const color3 rail{ .15f, .16f, .17f };
    // Frame / legs sit inside the coherent existing car floor.
    for( float side : { -.22f, .22f } ) {
        box( x - .10f, z + side, .27f, .045f, .31f, .47f, rail );
    }
    // Compact, shallow seat cushion and upholstered backrest. Native +X
    // is forward; the upright backrest is to the rear at negative X.
    box( x + .05f, z, .59f, .61f, .46f, .58f, cloth );
    box( x - .235f, z, .105f, .60f, .52f,
            part.broken ? .73f : 1.00f, cloth );
    if( !part.broken ) {
        for( float side : { -.275f, .275f } ) {
            box( x + .015f, z + side, .42f, .050f, .54f, .64f, shade );
        }
        // Headrests belong to the installed high-back/reclining seat only.
        if( reclining || part.id.find( "seat_back" ) != std::string::npos ) {
            for( float side : { -.085f, .085f } ) {
                box( x - .26f, z + side, .026f, .026f, .99f, 1.045f, rail );
            }
            box( x - .26f, z, .12f, .30f, 1.025f, 1.13f, cloth );
        }
        const auto pad = shade_paint( cloth, 1.14f );
        box( x + .08f, z, .44f, .41f, .578f, cabin_seat_surface, pad );
        const float pitch = .34f / finish.ribs;
        for( int i = 0; i < finish.ribs; ++i ) {
            const float base = .612f + i * pitch;
            box( x - .168f, z, .042f, .396f, base, base + pitch - .009f, pad );
        }
        for( float side : { -.239f, .239f } ) {
            box( x - .163f, z + side, .081f, .067f, .585f, .965f, shade );
        }
        // Seat-back pocket and reinforced hem are visible from the next row.
        box( x - .296f, z, .026f, .42f, .595f, .795f, shade );
        box( x - .309f, z, .034f, .435f, .772f, .8f, pad );
        box( x - .306f, z - .177f, .021f, .06f, .812f, .841f, finish.accent );
    }
}

template<typename Box>
bool emit_tall_cabin_part( const vehicle_view &v, const part_view &part, float rise,
                           const color3 &paint, const Box &box )
{
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const color3 steel{ .38f, .40f, .42f };
    const color3 material = part_paint( &part, paint );
    if( part.id == "board" || part.id == "hdboard" ) {
        const bool crosswise = part.variant.find( "horizontal" ) != std::string::npos;
        const float edge = part.variant.find( "rear" ) != std::string::npos ? -.46f : .46f;
        box( x + ( crosswise ? edge : 0.f ), z, crosswise ? .08f : .98f,
             crosswise ? .998f : .08f, .35f, part.broken ? .58f : 1.37f + rise, material );
    } else if( part.id == "v_curtain" || part.id == "aisle_curtain" ) {
        const bool across = part.id == "aisle_curtain";
        const float high = ( across ? 1.33f : 1.28f ) + rise;
        const float low = across ? .42f : .86f;
        const auto panel = panel_at( v, part );
        const float side = z + panel.outward * .34f;
        box( x, across ? z : side, across ? .05f : .90f, across ? .90f : .05f,
             high, high + .035f, steel );
        const int folds = part.open || part.broken ? 2 : 10;
        for( int i = 0; i < folds; ++i ) {
            const float offset = -.40f + .08f * i;
            box( x + ( across ? 0.f : offset ), across ? z + offset : side,
                 across ? .042f : .081f, across ? .081f : .042f, low, high,
                 shade_paint( material, i % 2 == 0 ? .85f : 1.f ) );
        }
    } else {
        return false;
    }
    return true;
}


bool is_steering_wheel( const part_view &part )
{
    return part.kind == role::other &&
           ( part.id == "controls" || part.id.find( "steering_controls" ) != std::string::npos );
}

template<typename Sink, typename Quad>
void emit_steering_wheel( Sink &sink, const Quad &quad, const vehicle_view &v, const part_view &part,
                          float vertical_scale, float steering = 0.f )
{
    const bool enclosed = vertical_scale > 1.f;
    const float x = float( part.mount_x - v.pivot_x ) + ( enclosed ? .49f : .32f );
    const float z = float( part.mount_y - v.pivot_y );
    constexpr float sine = .48f;
    constexpr float cosine = .877268f;
    const float radius = enclosed ? .184f : .215f;
    const float grip = enclosed ? .026f : .034f;
    const float height = enclosed ? .94f : 1.03f;
    const auto at_raw = [&]( float across, float rise, float depth ) -> point3 {
        return { x + sine * rise - cosine * depth,
                 height + ( cosine * rise + sine * depth ) / vertical_scale, z + across };
    };
    const float spin = part.broken ? 0.f : steering * 3.f * pi / 180.f;
    const float cs = std::cos( spin ), ss = std::sin( spin );
    const auto at = [&]( float across, float rise, float depth ) -> point3 {
        return at_raw( cs * across - ss * rise, ss * across + cs * rise, depth );
    };
    const float condition = part.broken ? .58f : .72f + .28f * std::clamp( part.health, 0.f, 1.f );
    const auto paint = [&]( float r, float g, float b ) -> color3 {
        return { r * condition, g * condition, b * condition };
    };

    // Smooth normals shade the rubber grip as a tube from either side of the wheel.
    constexpr int tube_segments = 8;
    constexpr int ring_segments = 3 * tube_segments;
    static const auto circle = [] {
        std::array<std::array<float, 2>, ring_segments> directions{};
        for( int i = 0; i < ring_segments; ++i ) {
            const float angle = 2.f * pi * i / ring_segments;
            directions[i] = { std::cos( angle ), std::sin( angle ) };
        }
        return directions;
    }();
    sink.textured( false );
    const color3 rubber = paint( .19f, .20f, .22f );
    sink.color( rubber[0], rubber[1], rubber[2] );
    sink.begin( fp3d_geometry::primitive::quads );
    const auto rim_vertex = [&]( int ring, int tube ) {
        const auto [across, rise] = circle[ring % ring_segments];
        const auto [radial, facing] = circle[( tube % tube_segments ) * ( ring_segments / tube_segments )];
        const point3 p = at_raw( ( radius + grip * radial ) * across, ( radius + grip * radial ) * rise,
                             grip * facing );
        sink.normal( sine * rise * radial - cosine * facing,
                     vertical_scale * ( cosine * rise * radial + sine * facing ), across * radial );
        sink.point( p.x, p.y, p.z );
    };
    for( int ring = 0; ring < ring_segments; ++ring ) {
        for( int tube = 0; tube < tube_segments; ++tube ) {
            rim_vertex( ring, tube );
            rim_vertex( ring + 1, tube );
            rim_vertex( ring + 1, tube + 1 );
            rim_vertex( ring, tube + 1 );
        }
    }
    sink.end();

    const color3 trim = paint( .42f, .45f, .48f );
    for( float side : { -1.f, 1.f } ) {
        cabin_frame_beam( quad, at( side * .048f, 0, -.004f ), at( side * radius * .93f, .052f, 0 ),
                          .040f, trim );
    }
    cabin_frame_beam( quad, at( 0, -.040f, -.004f ), at( 0, -.94f * radius, 0 ), .038f, trim );

    const auto hub = [&]( float width, float height, float front, float back, const color3 &color ) {
        const auto edge = [&]( int i, float depth, float scale ) {
            const float angle = ( 2.f * pi / 8 ) * i + pi / 8;
            return at( width * std::cos( angle ) * scale, height * std::sin( angle ) * scale, depth );
        };
        for( int i = 0; i < 8; ++i ) {
            quad( edge( i + 1, back, 1.f ), edge( i + 1, front, .83f ),
                  edge( i, front, .83f ), edge( i, back, 1.f ), color );
        }
        sink.color( color[0], color[1], color[2] );
        for( float depth : { back, front } ) {
            const bool forward = depth == front;
            const float sign = forward ? 1.f : -1.f;
            sink.normal( -cosine * sign, vertical_scale * sine * sign, 0.f );
            sink.begin( fp3d_geometry::primitive::triangle_fan );
            const point3 center = at( 0, 0, depth );
            sink.point( center.x, center.y, center.z );
            for( int i = 0; i <= 8; ++i ) {
                const point3 p = edge( forward ? i : -i, depth, forward ? .83f : 1.f );
                sink.point( p.x, p.y, p.z );
            }
            sink.end();
        }
    };
    hub( .083f, .066f, .040f, -.036f, paint( .24f, .26f, .29f ) );
    hub( .032f, .021f, .049f, .040f, trim );

    const color3 column = paint( .18f, .19f, .21f );
    const point3 mount = at_raw( 0, -.066f, -.225f );
    cabin_frame_beam( quad, at_raw( 0, 0, -.025f ), mount, .088f, column );
    cabin_frame_beam( quad, mount, { x + .10f, .25f, z }, .059f, column );
}


// Bicycle tyres have open centres and spokes, unlike the solid car wheel.
template<typename Sink, typename Beam, typename Box>
void emit_bicycle_wheel( Sink &sink, float x, float z, float radius, float half_width,
                        bool broken, const Beam &beam, const Box &box, float phase = 0.f )
{
    radius *= broken ? .83f : 1.f;
    const float y = radius + .012f;
    sink.textured( false );
    for( int i = 0; i < 32; ++i ) {
        const float a = phase + 2.f * pi * i / 32.f;
        const float b = phase + 2.f * pi * ( i + 1 ) / 32.f;
        sink.begin( fp3d_geometry::primitive::quads );
        for( int layer = 0; layer < 3; ++layer ) {
            sink.color( layer == 0 ? .08f : .57f, layer == 0 ? .09f : .60f,
                       layer == 0 ? .09f : .63f );
            if( layer == 0 ) {
                sink.normal( std::cos( .5f * ( a + b ) ), std::sin( .5f * ( a + b ) ), 0 );
            } else {
                sink.normal( 0, 0, layer == 1 ? -1.f : 1.f );
            }
            for( int j = 0; j < 4; ++j ) {
                const float angle = j == 0 || j == 3 ? a : b;
                const float r = layer == 0 || j < 2 ? radius : radius - .035f;
                const float side = layer == 0 ? ( j < 2 ? -half_width : half_width ) :
                                   ( layer == 1 ? -half_width : half_width );
                sink.point( x + r * std::cos( angle ), y + r * std::sin( angle ), z + side );
            }
        }
        sink.end();
    }
    const color3 steel{ .57f, .60f, .63f };
    if( !broken ) {
        // Close the inside of the rim, visible from oblique angles.
        sink.begin( fp3d_geometry::primitive::quad_strip );
        sink.color( .25f, .275f, .29f );
        for( int i = 0; i <= 32; ++i ) {
            const float a = phase + 2.f * pi * i / 32.f;
            sink.normal( -std::cos( a ), -std::sin( a ), 0 );
            for( float side : { half_width, -half_width } ) {
                sink.point( x + ( radius - .035f ) * std::cos( a ),
                            y + ( radius - .035f ) * std::sin( a ), z + side );
            }
        }
        sink.end();
    }
    // Lace spokes alternately to both hub flanges. The rim and the hub
    // turn together, with the flange width retained on narrow wheels.
    for( int i = 0; i < 16; ++i ) {
        const float a = phase + 2.f * pi * i / 16.f;
        const float offset = i % 2 ? half_width : -half_width;
        beam( {x + .025f * std::sin( a ), y - .025f * std::cos( a ), z + offset},
                          {x + ( radius - .035f ) * std::cos( a ),
                           y + ( radius - .035f ) * std::sin( a ), z}, .009f, steel );
    }
    box( x, z, .065f, 2.f * half_width + .042f, y - .035f, y + .035f, steel );
    for( float side : { -half_width, half_width } ) {
        box( x, z + side, .085f, .024f, y - .043f, y + .043f, { .21f, .24f, .26f } );
    }
}

bool cycle_frame_at( const vehicle_view &v, int x, int z )
{
    return std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &part ) {
        return part.kind == role::frame && !part.broken && part.mount_x == x && part.mount_y == z;
    } );
}

template<typename Wheel, typename Beam, typename Box>
bool emit_bicycle_part( const vehicle_view &v, const part_view &part, const Wheel &draw_wheel,
                        const Beam &beam, const Box &box )
{
    const float x = float( part.mount_x - v.pivot_x );
    const float z = float( part.mount_y - v.pivot_y );
    const color3 paint = part_paint( &part, part.broken ? color3{ .24f, .23f, .22f } :
                                    color3{ .38f, .39f, .39f } );
    const color3 steel{ .57f, .60f, .63f };
    const color3 rubber{ .10f, .11f, .12f };
    const auto mounted = [&]( const char *id ) {
        return std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
            return p.mount_x == part.mount_x && p.mount_y == part.mount_y && p.id == id;
        } );
    };
    const bool child_cycle = mounted( "wheel_tricycle" );
    const bool unicycle = mounted( "wheel_unicycle" );
    if( part.kind == role::wheel ) {
        if( child_cycle ) {
            for( const float side : { -.23f, .23f } ) {
                draw_wheel( x - .24f, z + side, .15f, .035f, part.broken );
            }
            draw_wheel( x + .28f, z, .22f, .037f, part.broken );
            return true;
        }
        if( unicycle || part.id.find( "wheel_bicycle" ) == 0 ) {
            const bool dirt = part.id == "wheel_bicycle_or";
            draw_wheel( x, z, dirt ? .39f : unicycle ? .30f : .35f,
                        dirt ? .044f : .025f, part.broken );
            return true;
        }
        return false;
    }
    if( part.kind == role::frame ) {
        if( part.broken ) {
            beam( { x - .14f, .36f, z }, { x + .13f, .45f, z }, .043f, paint );
            return true;
        }
        if( child_cycle ) {
            beam( { x - .24f, .16f, z - .23f }, { x - .24f, .16f, z + .23f }, .045f, steel );
            beam( { x - .24f, .17f, z }, { x + .25f, .45f, z }, .061f, paint );
            beam( { x + .28f, .23f, z }, { x + .20f, .72f, z }, .048f, paint );
            beam( { x + .20f, .72f, z - .22f }, { x + .20f, .72f, z + .22f }, .043f, steel );
            return true;
        }
        if( unicycle ) {
            for( const float side : { -.065f, .065f } ) {
                beam( { x, .31f, z + side }, { x, .64f, z + side }, .037f, paint );
            }
            return true;
        }
        // Form a continuous lower tube only between adjacent healthy frames.
        const point3 crank{ x, .40f, z };
        const point3 seat{ x - .18f, .98f, z };
        const point3 head{ x + .65f, .99f, z };
        if( mounted( "saddle" ) || mounted( "foot_pedals" ) ) {
            beam( crank, seat, .045f, paint );
            if( cycle_frame_at( v, part.mount_x + 1, part.mount_y ) ) {
                beam( seat, head, .045f, paint );
                beam( crank, head, .045f, paint );
            }
            if( cycle_frame_at( v, part.mount_x - 1, part.mount_y ) ) {
                for( float side : { -.045f, .045f } ) {
                    const point3 axle{ x - 1.f, .362f, z + side };
                    beam( axle, seat, .027f, paint );
                    beam( axle, crank, .027f, paint );
                }
            }
        }
        for( const int dir : { -1, 1 } ) {
            if( cycle_frame_at( v, part.mount_x + dir, part.mount_y ) ) {
                beam( crank, { x + dir * .50f, .40f, z }, .045f, paint );
            }
        }
        return true;
    }
    if( part.id == "wheel_mount_light_steerable" && !part.broken ) {
        const point3 neck{ x - .35f, .99f, z };
        const float axle_y = mounted( "wheel_bicycle_or" ) ? .402f : .362f;
        for( float side : { -.045f, .045f } ) {
            beam( {x, axle_y, z + side}, neck, .028f, steel );
        }
        beam( neck, {x - .32f, 1.16f, z}, .035f, steel );
        beam( {x - .32f, 1.16f, z - .27f},
              {x - .32f, 1.16f, z + .27f}, .032f, steel );
        for( float side : { -.23f, .23f } ) {
            box( x - .32f, z + side, .055f, .12f, 1.135f, 1.185f, rubber );
        }
        return true;
    }
    if( part.id == "saddle" ) {
        const float height = child_cycle ? .51f : unicycle ? .78f : 1.025f;
        const float post_x = x - ( child_cycle || unicycle ? 0.f : .18f );
        beam( {post_x, child_cycle ? .30f : unicycle ? .60f : .80f, z},
              {post_x, height + .01f, z}, .032f, steel );
        box( post_x - .04f, z, .23f, .22f, height, height + .055f, rubber );
        box( post_x + .12f, z, .15f, .085f, height + .010f, height + .05f, rubber );
        return true;
    }
    if( part.id == "foot_pedals" ) {
        const float pedal_x = x + ( child_cycle ? .28f : 0.f );
        const float axle_y = child_cycle ? .23f : unicycle ? .31f : .40f;
        beam( {pedal_x, axle_y, z - .13f}, {pedal_x, axle_y, z + .13f}, .04f, steel );
        for( float side : { -1.f, 1.f } ) {
            beam( {pedal_x, axle_y, z + side * .13f},
                  {pedal_x + side * .13f, axle_y - .06f, z + side * .13f}, .022f, steel );
            box( pedal_x + side * .13f, z + side * .19f, .11f, .13f,
                 axle_y - .08f, axle_y - .04f, rubber );
        }
        return true;
    }
    if( part.kind == role::engine || part.id.find( "storage_battery" ) != std::string::npos ) {
        // The electric bicycle carries a hub motor and a battery on its rack.
        if( part.kind == role::engine ) {
            box( x, z, .18f, .18f, .29f, .46f, steel );
        } else {
            box( x + .15f, z, .38f, .18f, .52f, .65f, rubber );
            beam( {x + .14f, .53f, z}, {x + .36f, .40f, z}, .043f, steel );
        }
        return true;
    }
    if( part.id == "basketsm" || part.id == "basketsm_external" ) {
        box( x, z, .40f, .34f, .73f, .76f, steel );
        for( int i = 0; i <= 4; ++i ) {
            const float dx = -.20f + .10f * i;
            const float dz = -.17f + .085f * i;
            for( float side : { -1.f, 1.f } ) {
                beam( {x + dx, .76f, z + side * .17f},
                                  {x + dx, .98f, z + side * .17f}, .012f, steel );
                beam( {x + side * .20f, .76f, z + dz},
                                  {x + side * .20f, .98f, z + dz}, .012f, steel );
            }
        }
        for( float y : { .85f, .98f } ) {
            for( float side : { -1.f, 1.f } ) {
                beam( {x - .20f, y, z + side * .17f},
                                  {x + .20f, y, z + side * .17f}, .012f, steel );
                beam( {x + side * .20f, y, z - .17f},
                                  {x + side * .20f, y, z + .17f}, .012f, steel );
            }
        }
        return true;
    }
    // Small brackets and controls must not become large opaque boxes.
    return part.id.find( "wheel_mount" ) == 0 || part.id == "horn_bicycle" ||
           part.id == "controls" || part.id == "controls_electronic";
}


std::optional<int> motorcycle_centerline( const vehicle_view &v )
{
    const auto saddle = std::find_if( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.id == "saddle" && ( p.variant == "motor" || p.variant == "scooter" );
    } );
    const auto wheel = std::find_if( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::wheel && ( p.id.find( "wheel_motorbike" ) == 0 ||
                                          p.variant.find( "scooter_" ) == 0 );
    } );
    if( saddle == v.parts.end() && wheel == v.parts.end() ) {
        return std::nullopt;
    }
    const int center = ( saddle != v.parts.end() ? saddle : wheel )->mount_y;
    const int reach = saddle == v.parts.end() ? 0 : 1;
    if( std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
        return p.kind == role::roof || p.id == "foot_pedals" ||
               ( p.kind == role::frame && std::abs( p.mount_y - center ) > reach );
    } ) ) {
        return std::nullopt;
    }
    return center;
}

std::optional<int> reverse_trike_centerline( const vehicle_view &v )
{
    const auto saddle = std::find_if( v.parts.begin(), v.parts.end(), []( const part_view &part ) {
        return part.id == "saddle" && part.variant == "motor";
    } );
    if( saddle == v.parts.end() || std::any_of( v.parts.begin(), v.parts.end(),
        []( const part_view &part ) { return part.kind == role::roof; } ) ) {
        return std::nullopt;
    }
    const auto has_mount = [&]( int y ) {
        return std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &part ) {
            return part.id == "wheel_mount_medium_steerable" &&
                   part.mount_x > saddle->mount_x && part.mount_y == y;
        } );
    };
    return has_mount( saddle->mount_y - 1 ) && has_mount( saddle->mount_y + 1 ) ?
           std::optional<int>( saddle->mount_y ) : std::nullopt;
}

float sidecar_wheel_offset( const vehicle_view &v, const part_view &part, int center )
{
    if( part.mount_y == center ) {
        return 0.f;
    }
    const bool passenger_mount = std::any_of( v.parts.begin(), v.parts.end(),
    [&]( const part_view &other ) {
        return other.kind == role::seat && other.mount_x == part.mount_x &&
               other.mount_y == part.mount_y;
    } );
    return passenger_mount ? ( part.mount_y > center ? .38f : -.38f ) : 0.f;
}

template<typename Beam, typename Box, typename Lamp>
bool emit_motorcycle_part( const vehicle_view &v, const part_view &part,
                           const Beam &beam, const Box &box, const Lamp &lamp,
                           int center, bool trike, bool scooter, bool inline_fork )
{
    const float x = float( part.mount_x - v.pivot_x );
    const float z = float( part.mount_y - v.pivot_y );
    const float condition = part.broken ? .52f : .60f + .40f * std::clamp( part.health, 0.f, 1.f );
    const color3 coating = part_paint( &part, shade_paint( { .39f, .39f, .39f }, condition ) );
    const color3 steel{ .53f * condition, .55f * condition, .57f * condition };
    const color3 frame = part.kind == role::frame ? coating :
                         color3{ .17f * condition, .18f * condition, .19f * condition };
    const color3 rubber{ .075f, .08f, .09f };
    const bool outboard = part.mount_y != center;
    if( part.kind == role::frame && part.broken ) {
        box( x, z, .34f, .12f, .32f, .41f, frame );
    } else if( outboard && part.kind == role::frame ) {
        const float inner = z + ( part.mount_y > center ? -.58f : .58f );
        beam( { x - .25f, .48f, inner }, { x, .37f, z }, .09f, steel );
        beam( { x + .25f, .48f, inner }, { x, .37f, z }, .09f, steel );
        if( !trike && cycle_frame_at( v, part.mount_x, center ) ) {
            beam( {x, .42f, z}, {x, .42f, static_cast<float>( center - v.pivot_y )}, .084f, steel );
        }
    } else if( outboard && part.kind == role::seat ) {
        // The native passenger seat carries the sidecar's open tub.
        box( x + .18f, z, .97f, .65f, .38f, .50f, coating );
        box( x + .53f, z, .34f, .57f, .47f, .70f, coating );
        for( float side : { -.31f, .31f } ) {
            box( x + .15f, z + side, .82f, .067f, .48f, .70f, coating );
        }
        box( x - .14f, z, .39f, .46f, .50f, .59f, rubber );
        box( x - .32f, z, .10f, .46f, .53f, .85f, rubber );
    } else if( outboard && !trike && part.id.find( "wheel_mount_light" ) == 0 ) {
        const float hub_z = z + sidecar_wheel_offset( v, part, center );
        box( x, ( z + hub_z ) * .5f, .22f, .23f + std::abs( hub_z - z ), .29f, .43f, steel );
        box( x, hub_z, .76f, .33f, .70f, .76f, coating );
    } else if( part.kind == role::frame && part.variant == "cover" ) {
        box( x, z, 1.f, .84f, .35f, .58f, frame );
        box( x + .05f, z, .90f, .84f, .58f, .80f, coating );
        box( x - .04f, z, .66f, .62f, .80f, .92f, coating );
    } else if( scooter && part.kind == role::frame && part.id == "frame_handle" ) {
        box( x + .17f, z, .91f, .41f, .24f, .36f, frame );
        box( x - .30f, z, .66f, .46f, .33f, .76f, coating );
        box( x - .41f, z, .45f, .37f, .75f, .84f, coating );
    } else if( part.kind == role::frame ) {
        box( x, z, 1.f, .12f, .36f, .44f, frame );
    } else if( trike && part.id == "wheel_mount_medium_steerable" ) {
        box( x, z, .22f, .25f, .29f, .45f, steel );
        box( x, z, .76f, .46f, .70f, .76f, coating );
    } else if( trike && part.id == "wheel_mount_medium" ) {
        beam( { x, .37f, z }, { x + .52f, .48f, z }, .102f, steel );
        beam( { x + .13f, .42f, z }, { x + .48f, .83f, z }, .08f, frame );
        box( x, z, .71f, .43f, .72f, .79f, coating );
    } else if( !inline_fork && part.id == "controls" ) {
        beam( { x + .45f, .79f, z }, { x + .62f, 1.15f, z }, .055f, steel );
        beam( { x + .62f, 1.15f, z - .32f }, { x + .62f, 1.15f, z + .32f }, .045f, steel );
        for( float side : { -.30f, .30f } ) {
            box( x + .62f, z + side, .064f, .13f, 1.12f, 1.18f, rubber );
        }
    } else if( part.id == "wheel_mount_light_steerable" ) {
        for( float side : { -.135f, .135f } ) {
            beam( {x, .35f, z + side}, {x - .43f, 1.02f, z + side}, .055f, steel );
        }
        box( x - .42f, z, .15f, .32f, .98f, 1.05f, frame );
        beam( {x - .43f, 1.02f, z}, {x - .52f, 1.19f, z}, .07f, steel );
        beam( {x - .52f, 1.19f, z - .32f}, {x - .52f, 1.19f, z + .32f}, .045f, steel );
        for( float side : { -.31f, .31f } ) {
            box( x - .52f, z + side, .065f, .16f, 1.16f, 1.22f, rubber );
        }
        box( x + .03f, z, .55f, .24f, .76f, .81f, coating );
        if( scooter ) {
            box( x - .26f, z, .25f, .45f, .48f, .99f, coating );
        }
    } else if( part.id == "wheel_mount_light" ) {
        for( float side : { -.14f, .14f } ) {
            beam( {x, .35f, z + side}, {x + .54f, .48f, z + side}, .067f, steel );
        }
        beam( {x + .20f, .42f, z}, {x + .49f, .83f, z}, .085f, frame );
        box( x + .14f, z, .78f, .26f, .81f, .89f, coating );
    } else if( scooter && part.id == "saddle" ) {
        box( x - .32f, z, .66f, .32f, .83f, .92f, rubber );
    } else if( part.id == "saddle" ) {
        beam( {x - .43f, .86f, z}, {x + .39f, .91f, z}, .10f, frame );
        if( cycle_frame_at( v, part.mount_x, part.mount_y ) ) {
            beam( {x - .18f, .41f, z}, {x - .36f, .86f, z}, .076f, frame );
            beam( {x + .27f, .41f, z}, {x + .36f, .90f, z}, .076f, frame );
        }
        box( x - .23f, z, .54f, .31f, .87f, .98f, rubber );
        box( x + .09f, z, .27f, .24f, .90f, .98f, rubber );
        for( float side : { -.24f, .24f } ) {
            box( x - .13f, z + side, .14f, .19f, .42f, .47f, steel );
        }
    } else if( scooter && ( part.kind == role::engine || part.id.find( "storage_battery" ) !=
                            std::string::npos || part.id == "tank_small" ) ) {
        const bool engine = part.kind == role::engine;
        box( x + ( engine ? -.46f : -.12f ), z, .28f, .31f, .31f, .53f, steel );
    } else if( part.id == "tank_small" || ( trike && part.id == "tank_medium" ) ) {
        if( cycle_frame_at( v, part.mount_x, part.mount_y ) ) {
            beam( {x + .13f, .42f, z}, {x + .38f, .73f, z}, .085f, frame );
        }
        box( x + .38f, z, .53f, .35f, .69f, .96f, coating );
        box( x + .40f, z, .40f, .29f, .95f, 1.02f, coating );
        box( x + .46f, z, .105f, .105f, 1.02f, 1.045f, steel );
    } else if( part.kind == role::engine ) {
        box( x + .13f, z, .47f, .36f, .28f, .52f, frame );
        box( x + .20f, z, .27f, .28f, .50f, .72f, steel );
        for( float height : { .53f, .59f, .65f } ) {
            box( x + .20f, z, .31f, .34f, height, height + .025f, steel );
        }
    } else if( part.id == "muffler" ) {
        beam( {x + 1.02f, .39f, z + .20f}, {x + .38f, .63f, z + .20f}, .057f, steel );
        box( x + .10f, z + .20f, .59f, .13f, .58f, .70f, steel );
    } else if( part.id == "motorcycle_headlight" ) {
        const bool on_fork = std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
            return p.mount_x == part.mount_x && p.mount_y == part.mount_y &&
                   p.id == "wheel_mount_light_steerable";
        } );
        const float lens_x = x + ( trike ? 1.38f : on_fork ? -.27f :
                                   inline_fork ? .73f : .36f );
        box( lens_x, z, .19f, .24f, .91f, 1.09f, frame );
        lamp( part, lens_x + .10f, z, .035f, .19f, .94f, 1.06f );
    } else if( part.id == "motorcycle_kickstand" ) {
        beam( {x - .26f, .38f, z - .11f}, {x - .59f, .29f, z - .22f}, .045f, steel );
    } else if( part.id == "box" ) {
        box( x + .10f, z, outboard ? .44f : .30f, .32f, outboard ? .49f : .89f,
             outboard ? .68f : 1.07f, frame );
    } else if( part.kind == role::armor ) {
        box( x + .28f, z, .12f, .69f, .37f, .63f, steel );
    } else {
        // These small parts fit within the frame or controls assembly.
        return part.id == "controls" || part.id == "controls_electronic" ||
               part.id == "horn_car" || part.id == "vehicle_alarm" ||
               part.id == "alternator_motorbike" || part.id.find( "battery_motorbike" ) == 0;
    }
    return true;
}

struct wheel_spec {
    float lateral_offset;
    bool narrow;
};

#include "fp3d_vehicle_carts.inc"

bool boat_hull_part( const part_view &part )
{
    return part.id == "boat_board" || part.id == "metal_boat_hull" ||
           part.id == "plastic_boat_hull" || part.id == "carbonfiber_boat_hull" ||
           part.id == "inflatable_section" || part.id == "inflatable_airbag";
}

using boat_hull_cells = std::map<std::pair<int, int>, const part_view *>;

boat_hull_cells installed_boat_hull( const vehicle_view &v )
{
    boat_hull_cells cells;
    for( const auto &part : v.parts ) {
        if( !boat_hull_part( part ) ) {
            continue;
        }
        const auto key = std::make_pair( part.mount_x, part.mount_y );
        auto [it, inserted] = cells.try_emplace( key, &part );
        // The airbag and its structural section share a mount. Draw one
        // flotation module, using the airbag's actual damage state.
        if( !inserted && part.id == "inflatable_airbag" ) {
            it->second = &part;
        }
    }
    return cells;
}

template<typename Box, typename Quad, typename Beam>
void emit_boat_hull( const vehicle_view &v, const boat_hull_cells &cells,
                     bool amphibious, bool cabin, const Box &box, const Quad &quad,
                     const Beam &beam )
{
    // Keep the existing simulation/rider reference plane. The keel alone
    // extends below the native water surface (-.18), while the deck and
    // cabin remain at their normal world-space height.
    for( const auto &[mount, part] : cells ) {
        const int ix = mount.first;
        const int iz = mount.second;
        const float x = ix - v.pivot_x;
        const float z = iz - v.pivot_y;
        const bool inflatable = part->id == "inflatable_airbag" ||
                                part->id == "inflatable_section";
        const bool inflated = part->id == "inflatable_airbag" && !part->broken;
        const bool wood = part->id == "boat_board";
        const color3 fallback = wood ? color3{ .46f, .30f, .17f } :
                                inflatable ? color3{ .27f, .38f, .25f } :
                                part->id == "carbonfiber_boat_hull" ? color3{ .19f, .20f, .22f } :
                                color3{ .42f, .46f, .49f };
        const color3 paint = shade_paint( part_paint( part, fallback ),
                                        part->broken ? .58f : 1.f );
        if( part->broken ) {
            box( x, z, .58f, .42f, .015f, .09f, paint );
            continue;
        }
        const auto afloat = [&]( int xx, int zz ) {
            const auto it = cells.find( {xx, zz} );
            return it != cells.end() && !it->second->broken;
        };
        const float top = amphibious || cabin ? .28f : .40f;
        const float deck = amphibious || cabin ? .23f : .12f;
        // Each lattice corner has one position shared by all incident hull
        // cells. Insetting every tile separately opened the keel and deck.
        struct station {
            point3 rim, inner, deck, chine, keel;
        };
        const auto corner = [&]( int dx, int dz ) -> station {
            const bool along = afloat( ix + dx, iz );
            const bool across = afloat( ix, iz + dz );
            const bool diag = afloat( ix + dx, iz + dz );
            const bool end = !along && !diag;
            const bool side = !across && !diag;
            const float tx = end ? dx : 0.f;
            const float tz = side ? dz : 0.f;
            const bool stem = end && side && !amphibious && !cabin && !inflatable;
            const float taper = stem ? ( dx > 0 ? .34f : wood ? .23f : .17f ) : 0.f;
            const float edge_x = x + dx * .5f;
            const float edge_z = z + dz * .5f - taper * dz;
            const float rise = stem ? ( dx > 0 ? .105f : .045f ) : 0.f;
            const float keel = inflatable ? -.21f : -.34f;
            const float bevel = stem ? .075f : .19f;
            return {
                {edge_x, top + rise, edge_z},
                {edge_x - tx * .062f, top + rise, edge_z - tz * .062f},
                {edge_x - tx * .062f, deck, edge_z - tz * .062f},
                {edge_x - tx * .04f, -.055f, edge_z - tz * .032f},
                {edge_x - tx * .16f, keel + .48f * rise, edge_z - tz * bevel}
            };
        };
        const std::array<station, 4> hull{ corner( -1, -1 ), corner( 1, -1 ),
                                           corner( 1, 1 ), corner( -1, 1 ) };
        const auto &a = hull[0], &b = hull[1], &c = hull[2], &d = hull[3];
        const color3 trim = wood ? color3{ .73f, .53f, .31f } : shade_paint( paint, 1.28f );
        const color3 deep = shade_paint( paint, .54f );
        if( !inflatable || inflated ) {
            quad( a.keel, b.keel, c.keel, d.keel, deep );
        }
        quad( a.deck, d.deck, c.deck, b.deck, shade_paint( paint, 1.13f ) );
        if( wood && !cabin ) {
            for( float t : { .25f, .50f, .75f } ) {
                beam( {a.deck.x, deck, a.deck.z + t * ( d.deck.z - a.deck.z )},
                      {b.deck.x, deck, b.deck.z + t * ( c.deck.z - b.deck.z )}, .012f, deep );
            }
        }
        const std::array<bool, 4> boundary{ {
                !afloat( ix, iz - 1 ), !afloat( ix + 1, iz ),
                !afloat( ix, iz + 1 ), !afloat( ix - 1, iz )
            } };
        for( int i = 0; i < 4; ++i ) {
            if( !boundary[i] || ( inflatable && !inflated ) ) {
                continue;
            }
            const auto &u = hull[i], &w = hull[( i + 1 ) % 4];
            quad( u.keel, u.chine, w.chine, w.keel, shade_paint( paint, .74f ) );
            quad( u.chine, u.rim, w.rim, w.chine, paint );
            quad( u.rim, u.inner, w.inner, w.rim, trim );
            quad( w.inner, u.inner, u.deck, w.deck, shade_paint( paint, .85f ) );
            if( inflatable ) {
                // Rounded pontoon, with seam bands on its two ends.
                const auto tube = [&]( const point3 &p, int k ) -> point3 {
                    const float angle = k * pi / 5.f;
                    const float t = .135f * std::cos( angle );
                    return { p.x + ( i == 1 || i == 3 ? t : 0.f ),
                             p.y - .07f + .135f * std::sin( angle ),
                             p.z + ( i == 0 || i == 2 ? t : 0.f ) };
                };
                for( int k = 0; k < 10; ++k ) {
                    const auto p = tube( u.rim, k ), q = tube( w.rim, k );
                    const auto r = tube( w.rim, k + 1 ), s = tube( u.rim, k + 1 );
                    quad( p, q, r, s, k == 2 ? trim : paint );
                    point3 left = u.rim, right = w.rim;
                    left.y -= .07f;
                    right.y -= .07f;
                    quad( left, p, s, s, deep );
                    quad( right, r, q, q, deep );
                }
            } else {
                beam( u.rim, w.rim, .043f, trim );
                const auto band = []( const station &p ) -> point3 {
                    return { p.rim.x, p.rim.y - .095f, p.rim.z };
                };
                beam( band( u ), band( w ), .036f, deep );
            }
        }
    }
}

#include "fp3d_vehicle_aircraft.inc"

template<typename Box, typename Beam, typename Quad>
void emit_aircraft_rotor( const vehicle_view &v, const part_view &part,
                         const Box &box, const Beam &beam, const Quad &quad, float rotor_phase )
{
    const float radius = rotor_radius( part );
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const bool tiltrotor = part.id == "heavy_duty_military_osprey_rotors";
    const float base = tiltrotor ? 1.53f : 1.68f;
    const float height = tiltrotor ? 2.09f : 2.17f;
    const color3 metal = part_paint( &part, { .34f, .36f, .37f } );
    const color3 trim = shade_paint( metal, .70f );
    box( x, z, tiltrotor ? .82f : .40f, tiltrotor ? .80f : .40f,
         base - .13f, base + .10f, metal );
    box( x, z, .18f, .18f, base + .08f, height + .09f, trim );
    if( part.broken ) {
        // A damaged rotor retains only its installed hub and short stubs.
        box( x, z, .65f, .19f, height - .05f, height + .05f, trim );
        return;
    }
    box( x, z, .45f, .45f, height - .08f, height + .12f, metal );
    const int blades = tiltrotor ? 3 : 4;
    for( int i = 0; i < blades; ++i ) {
        const float a = .30f + rotor_phase + 2.f * pi * i / blades;
        const float dx = std::cos( a );
        const float dz = std::sin( a );
        beam( {x + .18f * dx, height, z + .18f * dz},
              {x + .74f * dx, height, z + .74f * dz}, .13f, trim );
        // Thin swept airfoil with a contrasting tip, on the existing shaft phase.
        const auto section = [&]( float reach, float chord, float sweep ) {
            const auto blade = [&]( float width, float y ) -> point3 {
                return { x + reach * dx - ( width - sweep ) * dz, height + y,
                         z + reach * dz + ( width - sweep ) * dx };
            };
            return std::array<point3, 4>{ blade( -chord, -.016f ), blade( -chord, .018f ),
                                          blade( chord, .018f ), blade( chord, -.016f ) };
        };
        const auto root = section( .65f, .145f, 0.f );
        const auto band = section( radius - .22f, .103f, .15f );
        const auto tip = section( radius - .015f, .079f, .20f );
        const color3 mark{ .92f, .64f, .13f };
        for( int k = 0; k < 4; ++k ) {
            const int j = ( k + 1 ) % 4;
            quad( root[k], root[j], band[j], band[k], trim );
            quad( band[k], band[j], tip[j], tip[k], mark );
        }
        quad( root[3], root[2], root[1], root[0], trim );
        quad( tip[0], tip[1], tip[2], tip[3], mark );
    }
}

bool rail_wheel_part( const part_view &part )
{
    return part.kind == role::wheel && part.id.find( "rail_wheel" ) == 0;
}

bool engineering_attachment( const part_view &part )
{
    return part.id == "forklift_fork" || part.id == "counterweight" ||
           part.id == "crane_medium" || part.id == "crane_medium_internal" || part.id == "rockwheel" ||
           part.id == "vehicle_scoop";
}

template<typename Quad>
void emit_engineering_drum( float x, float z, float height, float radius,
                            float width, const color3 &metal, bool caps, const Quad &quad,
                            float phase = 0.f )
{
    constexpr int segments = 24;
    for( int i = 0; i < segments; ++i ) {
        const float a = phase + 2.f * pi * i / segments;
        const float b = phase + 2.f * pi * ( i + 1 ) / segments;
        const float ax = x + radius * std::cos( a );
        const float ay = height + radius * std::sin( a );
        const float bx = x + radius * std::cos( b );
        const float by = height + radius * std::sin( b );
        const float lo = z - width * .5f;
        const float hi = z + width * .5f;
        quad( {ax, ay, lo}, {bx, by, lo}, {bx, by, hi}, {ax, ay, hi}, metal );
        if( caps ) {
            const color3 end = shade_paint( metal, .78f );
            quad( {x, height, lo}, {bx, by, lo}, {ax, ay, lo}, {ax, ay, lo}, end );
            quad( {x, height, hi}, {ax, ay, hi}, {bx, by, hi}, {bx, by, hi}, end );
        }
    }
}

// Frame-mounted details are independent of wheel spin. The axle boxes
// sit outside the flange and the steps follow installed doors only.
template<typename Box, typename Beam>
void emit_rail_body( const vehicle_view &v, const shell_profile &profile,
                     const silhouette &shape, const Box &box, const Beam &beam )
{
    const color3 sill{ .135f, .17f, .195f };
    const color3 bright{ .77f, .81f, .80f };
    const color3 stripe{ .83f, .405f, .095f };
    const bool locomotive = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
        return p.kind == role::engine && !p.broken;
    } );
    if( !shape.rail_cabin ) {
        return;
    }
    for( const auto &entry : shape.rows ) {
        const int ix = entry.first;
        const float x = ix - v.pivot_x;
        for( const int sign : { -1, 1 } ) {
            const int iz = sign < 0 ? entry.second.first : entry.second.second;
            const auto &c = profile.cells.at( {ix, iz} );
            const float z = iz - v.pivot_y + sign * .46f;
            box( x, z - sign * .052f, 1.f, .145f, .185f, .32f, sill );
            if( c.door && !c.door_broken ) {
                for( int i = 0; i < 2; ++i ) {
                    const float h = .12f + i * .10f;
                    box( x, z + sign * ( .15f - .075f * i ), .83f, .17f, h, h + .033f, bright );
                    for( const float dx : { -.36f, .36f } ) {
                        box( x + dx, z + sign * .08f, .045f, .13f, h, .31f, sill );
                    }
                }
            }
            if( c.door_open || c.door_broken || c.body_broken || ( !c.window && !c.body && !c.door ) ) {
                continue;
            }
            const float skin = z + sign * .04f;
            box( x, skin, 1.f, .025f, .58f, .685f, locomotive ? stripe : sill );
            box( x, skin, 1.f, .025f, .71f, .738f, locomotive ? bright : stripe );
            if( !cabin_roof_supports( profile, shape, ix, iz ) ) {
                continue;
            }
            const float top = 1.42f + shape.rise_at( ix );
            const float outer = native_roof_edge_at_row( v, profile, shape, ix, sign > 0 );
            box( x, outer, 1.f, .065f, top - .09f, top, sill );
            if( locomotive && c.body && !c.window && !c.door && !c.halfboard ) {
                const float vent = ( z + outer ) * .5f + sign * .046f;
                box( x, vent, .80f, .036f, top - .56f, top - .19f, sill );
                for( int i = 0; i < 5; ++i ) {
                    const float y = top - .53f + .068f * i;
                    box( x, vent + sign * .023f, .75f, .027f, y, y + .024f,
                         shade_paint( profile.paint, 1.31f ) );
                }
            }
        }
        if( ix != shape.x_min && ix != shape.x_max ) {
            continue;
        }
        const float sign = ix == shape.x_min ? -1.f : 1.f;
        const float end = x + sign * .53f;
        const float mid = ( entry.second.first + entry.second.second ) * .5f - v.pivot_y;
        const float width = entry.second.second - entry.second.first + .86f;
        box( end, mid, .19f, width, .165f, .305f, sill );
        box( end + sign * .14f, mid, .32f, .25f, .17f, .28f, sill );
        box( end + sign * .29f, mid, .13f, .39f, .15f, .30f, shade_paint( sill, .68f ) );
        for( float side : { -1.f, 1.f } ) {
            const float zz = mid + side * width * .34f;
            box( end + sign * .10f, zz, .22f, .20f, .18f, .29f, profile.paint );
            box( end + sign * .22f, zz, .085f, .39f, .13f, .34f, sill );
            for( int i = 0; i < 3; ++i ) {
                const float z = mid + side * ( width * .44f - .22f * i );
                beam( {end + sign * .10f, .18f, z}, {end + sign * .10f, .29f, z - side * .115f},
                      .050f, stripe );
            }
        }
    }
}

template<typename Box, typename Quad>
void emit_rail_wheel( float x, float z, float radius, float flange_side,
                      bool broken, const color3 &metal, const Box &box, const Quad &quad,
                      float phase = 0.f )
{
    const float r = broken ? radius * .67f : radius;
    const float y = r + .015f;
    emit_engineering_drum( x, z, y, r, .16f, metal, true, quad, phase );
    if( !broken ) {
        emit_engineering_drum( x, z + flange_side * .095f, y,
                               r + .035f, .035f, shade_paint( metal, .72f ), true, quad, phase );
        emit_engineering_drum( x, z, y, r * .30f, .24f,
                               shade_paint( metal, .64f ), true, quad, phase );
    }
    if( !broken ) {
        const float face = z - flange_side * .146f;
        const color3 axle{ .19f, .22f, .235f };
        // Recessed bearing cap and leaf spring stack on the outboard side.
        box( x, face, .36f * r, .102f, y - .19f * r, y + .37f * r, axle );
        for( int i = 0; i < 3; ++i ) {
            const float h = y + r * ( .30f + .09f * i );
            box( x, face, r * ( .92f + .23f * i ), .104f, h, h + .075f * r,
                 shade_paint( metal, .65f + .08f * i ) );
        }
        box( x, face - flange_side * .06f, r * .24f, .032f, y - .11f * r,
             y + .13f * r, { .66f, .60f, .42f } );
    }
    box( x, z, .16f, .15f, y + .08f, std::max( .35f, y + .10f ),
         shade_paint( metal, .62f ) );
}

template<typename Box, typename Beam, typename Quad>
bool emit_engineering_part( const vehicle_view &v, const part_view &part, const Box &box,
                            const Beam &beam, const Quad &quad, float phase )
{
    if( !engineering_attachment( part ) ) {
        return false;
    }
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const float wear = part.broken ? .58f : .7f + .3f * std::clamp( part.health, 0.f, 1.f );
    const color3 metal = shade_paint( { .40f, .42f, .43f }, wear );
    const color3 paint = shade_paint( part_paint( &part, { .43f, .45f, .42f } ), wear );
    if( part.id == "counterweight" ) {
        box( x, z, .86f, .92f, .28f, part.broken ? .48f : .90f, paint );
        if( !part.broken ) {
            box( x - .35f, z, .14f, .96f, .38f, .76f, metal );
        }
    } else if( part.id == "forklift_fork" ) {
        box( x - .39f, z, .18f, .85f, .20f, .42f, metal );
        if( !part.broken ) {
            for( float dz : { -.27f, .27f } ) {
                box( x - .39f, z + dz, .14f, .12f, .25f, 1.62f, metal );
                box( x + .05f, z + dz, .94f, .11f, .12f, .19f, metal );
            }
            box( x - .38f, z, .16f, .76f, 1.49f, 1.59f, paint );
            // Folded hydraulic lift and polished piston at the actual mast.
            const color3 piston{ .57f, .60f, .62f };
            beam( {x - .45f, .40f, z}, {x - .45f, .97f, z}, .14f, paint );
            beam( {x - .45f, .97f, z}, {x - .45f, 1.48f, z}, .067f, piston );
        }
    } else if( part.id == "crane_medium_internal" ) {
        // The internal tow-truck boom has its own real installed mount.
        // Keep a compact rear-facing folded arm; no simulated towing link.
        box( x, z, .65f, .63f, .30f, .59f, paint );
        if( !part.broken ) {
            beam( {x + .27f, .55f, z}, {x - .30f, 1.15f, z}, .19f, paint );
            beam( {x - .30f, 1.15f, z}, {x - .70f, .51f, z}, .16f, paint );
            beam( {x + .18f, .48f, z}, {x - .22f, .99f, z}, .07f, metal );
            box( x - .70f, z, .16f, .68f, .41f, .58f, metal );
            for( float dz : { -.30f, .30f } ) {
                box( x - .65f, z + dz, .39f, .12f, .38f, .48f, metal );
            }
        }
    } else if( part.id == "crane_medium" ) {
        box( x - .25f, z, .55f, .64f, .30f, .62f, paint );
        const bool ahead_of_glass = std::any_of( v.parts.begin(), v.parts.end(),
        [&]( const part_view &p ) {
            return p.mount_x == part.mount_x - 1 && p.mount_y == part.mount_y &&
                   p.kind == role::window && p.id.find( "windshield" ) != std::string::npos;
        } );
        if( ahead_of_glass ) {
            // Close the walls of the recessed tool pocket under the cowl.
            box( x - .46f, z, .075f, .99f, .32f, .99f, metal );
            for( const float side : { -.485f, .485f } ) {
                box( x, z + side, 1.f, .034f, .33f, .85f, metal );
            }
        }
        if( !part.broken && ahead_of_glass ) {
            // Transport position. Keep the base at its installed mount
            // and nest the piston and hook below the cab's window sill.
            const point3 elbow{ x + .38f, .76f, z };
            beam( {x - .25f, .56f, z}, elbow, .17f, paint );
            beam( elbow, {x + .79f, .39f, z}, .14f, paint );
            beam( {x - .18f, .55f, z}, {x + .23f, .71f, z}, .09f, metal );
            beam( {x + .35f, .69f, z}, {x + .60f, .36f, z}, .059f, metal );
            box( x + .77f, z, .15f, .17f, .26f, .42f, metal );
        } else if( !part.broken ) {
            beam( {x - .25f, .55f, z}, {x - .08f, 1.39f, z}, .19f, paint );
            beam( {x - .08f, 1.39f, z}, {x + .61f, 1.82f, z}, .15f, paint );
            beam( {x - .23f, .66f, z}, {x + .02f, 1.17f, z}, .11f, metal );
            beam( {x + .02f, 1.17f, z}, {x + .24f, 1.57f, z}, .057f,
                  { .57f, .60f, .62f } );
            beam( {x + .61f, 1.82f, z}, {x + .61f, 1.43f, z}, .035f, metal );
            box( x + .61f, z, .13f, .12f, 1.34f, 1.46f, metal );
        }
    } else if( part.id == "rockwheel" ) {
        beam( {x - .49f, .49f, z}, {x, .49f, z}, .18f, paint );
        if( !part.broken ) {
            emit_engineering_drum( x, z, .51f, .48f, .16f, metal, true, quad, phase );
            for( int i = 0; i < 16; ++i ) {
                const float a = phase + 2.f * pi * i / 16;
                beam( {x + .43f * std::cos( a ), .51f + .43f * std::sin( a ), z},
                      {x + .53f * std::cos( a ), .51f + .53f * std::sin( a ), z}, .065f, paint );
            }
        }
    } else {
        // The sweeper's actual scoop is a low, open collection tray.
        box( x, z, .75f, .87f, .10f, .17f, metal );
        if( !part.broken ) {
            box( x - .35f, z, .08f, .87f, .16f, .43f, paint );
            for( float dz : { -.41f, .41f } ) {
                box( x, z + dz, .75f, .07f, .16f, .36f, paint );
            }
            box( x + .29f, z, .12f, .78f, .11f, .20f, metal );
        }
    }
    return true;
}

bool farm_implement( const part_view &part )
{
    return part.id == "plow" || part.id == "reaper" || part.id == "reaper_advanced" ||
           part.id == "seed_drill" || part.id == "seed_drill_advanced";
}

template<typename Box, typename Beam>
bool emit_farm_part( const vehicle_view &v, const part_view &part, bool tractor,
                     bool wagon, bool enclosed, const Box &box, const Beam &beam, float phase )
{
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const float wear = part.broken ? .58f : .65f + .35f * std::clamp( part.health, 0.f, 1.f );
    const color3 steel = shade_paint( { .40f, .42f, .43f }, wear );
    const color3 wood = shade_paint( part_paint( &part, { .48f, .32f, .18f } ), wear );
    const color3 paint = shade_paint( part_paint( &part, { .40f, .43f, .40f } ), wear );
    const float deck = enclosed ? .35f : .54f;
    if( farm_implement( part ) ) {
        box( x, z, .84f, .12f, .35f, .46f, steel );
        if( part.broken ) {
            return true;
        }
        if( part.id == "plow" ) {
            for( float dz : { -.31f, 0.f, .31f } ) {
                beam( { x + .24f, .42f, z + dz }, { x - .20f, .12f, z + dz }, .065f, steel );
                box( x - .22f, z + dz, .24f, .20f, .095f, .23f, steel );
            }
        } else if( part.id.find( "reaper" ) == 0 ) {
            box( x, z, .42f, .94f, .18f, .30f, paint );
            for( int i = -3; i <= 3; ++i ) {
                box( x + .25f, z + i * .12f + .023f * std::sin( phase ),
                     .16f, .065f, .12f, .19f, steel );
            }
            beam( { x, .40f, z - .43f }, { x, .40f, z + .43f }, .085f, steel );
        } else {
            box( x, z, .57f, .83f, .40f, .75f, paint );
            box( x, z, .63f, .88f, .72f, .80f, steel );
            for( int i = -2; i <= 2; ++i ) {
                beam( { x, .42f, z + i * .16f }, { x - .22f, .11f, z + i * .16f }, .055f, steel );
            }
        }
    } else if( wagon && part.id == "frame_wood" && !enclosed ) {
        box( x, z, .98f, .98f, .42f, .54f, wood );
        if( !part.broken ) {
            for( float dz : { -.38f, .38f } ) {
                box( x, z + dz, .98f, .12f, .32f, .43f, wood );
            }
        }
    } else if( wagon && part.id == "seat_wood" ) {
        box( x, z, .82f, .85f, deck, deck + .18f, wood );
        if( !part.broken ) {
            box( x - .34f, z, .10f, .85f, deck + .15f, deck + .57f, wood );
        }
    } else if( wagon && part.id == "wood box" ) {
        box( x, z, .82f, .82f, deck, deck + .09f, wood );
        if( !part.broken ) {
            for( float side : { -.38f, .38f } ) {
                box( x + side, z, .075f, .82f, deck, deck + .38f, wood );
                box( x, z + side, .82f, .075f, deck, deck + .38f, wood );
            }
        }
    } else if( wagon && part.id == "yoke_harness" ) {
        if( !part.broken ) {
            beam( { x - .49f, .51f, z }, { x + .45f, .79f, z }, .085f, wood );
            beam( { x + .30f, .79f, z - .28f }, { x + .30f, .79f, z + .28f }, .08f, wood );
        }
    } else if( wagon && part.id == "reins_tackle" ) {
        if( !part.broken ) {
            beam( { x, deck + .35f, z }, { x + .49f, .79f, z }, .035f, wood );
        }
    } else if( wagon && part.id == "wooden_aisle" ) {
        box( x, z, .98f, .90f, deck - .035f, deck, wood );
    } else if( tractor && !enclosed && part.kind == role::frame ) {
        box( x, z, .90f, .25f, .44f, .58f, steel );
        box( x, z, .25f, .90f, .44f, .58f, steel );
    } else if( tractor && !enclosed && part.kind == role::body ) {
        box( x, z, .94f, .72f, .53f, part.broken ? .72f : 1.12f, paint );
    } else if( tractor && !enclosed && part.kind == role::engine ) {
        box( x, z, .72f, .62f, .53f, part.broken ? .72f : 1.02f, paint );
        if( !part.broken ) {
            box( x + .27f, z, .07f, .52f, .65f, 1.03f, steel );
            box( x - .26f, z + .24f, .09f, .09f, .98f, 1.48f, steel );
        }
    } else if( tractor && !enclosed && part.kind == role::seat ) {
        box( x, z, .54f, .55f, .58f, .83f, steel );
        if( !part.broken ) {
            box( x - .24f, z, .10f, .52f, .81f, 1.15f, steel );
        }
    } else {
        return false;
    }
    return true;
}

template<typename Box, typename Beam>
void emit_wooden_wheel( float x, float z, float radius, bool broken,
                        const color3 &wood, const Box &box, const Beam &beam, float phase = 0.f )
{
    const color3 rim = shade_paint( wood, .72f );
    const float height = radius + .012f;
    box( x, z, .18f, .20f, height - .09f, height + .09f, wood );
    if( !broken ) {
        const color3 iron{ .23f, .24f, .235f };
        box( x, z, .135f, .23f, height - .068f, height + .068f, iron );
        box( x, z, .065f, .25f, height - .033f, height + .033f, { .63f, .47f, .27f } );
    }
    constexpr int segments = 20;
    for( int i = 0; i < segments; ++i ) {
        if( broken && i >= 8 ) {
            continue;
        }
        const float a = phase + 2.f * pi * i / segments;
        const float b = phase + 2.f * pi * ( i + 1 ) / segments;
        const point3 p{ x + radius * std::cos( a ), height + radius * std::sin( a ), z };
        const point3 q{ x + radius * std::cos( b ), height + radius * std::sin( b ), z };
        beam( p, q, .072f, rim );
        if( i % 2 == 0 ) {
            beam( { x, height, z }, p, .045f, wood );
        }
    }
}

wheel_spec wheel_placement( const vehicle_view &v, const part_view &part,
                            const shell_profile &profile )
{
    const bool narrow = part.id.find( "bicycle" ) != std::string::npos ||
                        part.id.find( "motorbike" ) != std::string::npos;
    float middle = 0;
    int count = 0;
    for( const part_view &other : v.parts ) {
        if( other.kind == role::frame ) {
            middle += other.mount_y;
            ++count;
        }
    }
    if( count > 0 ) {
        middle /= count;
    }
    const float side = part.mount_y >= middle ? 1.0f : -1.0f;
    // On enclosed vehicles the native wheel cell has a painted
    // perimeter panel near +/- .46 Z. Push the real tyre sideways
    // only far enough for its outer sidewall to remain visible
    // through the wheel arch, not hidden inside the red metal.
    // Dual tires occupy separate native mounts; keep the inner tire inboard.
    if( part.id == "wheel_wide" || part.id == "wheel_armor" ) {
        const bool outer_neighbor = std::any_of( v.parts.begin(), v.parts.end(),
        [&]( const part_view &other ) {
            return other.kind == role::wheel && other.id == part.id &&
                   other.mount_x == part.mount_x &&
                   other.mount_y == part.mount_y + static_cast<int>( side );
        } );
        if( outer_neighbor ) {
            return { 0.f, false };
        }
    }
    const float lateral = narrow && profile.centerline_motorcycle_cabin ?
                          0.0f : narrow ? .10f :
                          profile.enclosed ? .50f : .22f;
    return { side * lateral, narrow };
}

template<typename Emit>
bool emit_modular_part( const vehicle_view &v, const part_view &part, const shell_profile &profile,
                        const std::optional<fp3d_materials::uv_rect> &art, const Emit &emit,
                        float roof_rise = 0.f )
{
    const float x = float( part.mount_x - v.pivot_x );
    const float z = float( part.mount_y - v.pivot_y );
    const float health = std::clamp( part.health, 0.f, 1.f );
    const float damage = part.broken ? .57f : .55f + .45f * health;
    const std::array<float, 3> metal{ .47f * damage, .50f * damage, .53f * damage };
    const color3 paint = part_paint( &part, shade_paint( profile.paint, damage ) );
    const std::array<float, 3> interior{ .29f * damage, .27f * damage, .25f * damage };
    if( part.id == "wing_mirror" ) {
        const float side = panel_at( v, part ).outward;
        emit( x, z - side * .46f, .075f, .34f, .97f, 1.03f, metal );
        if( !part.broken ) {
            emit( x, z - side * .30f, .11f, .24f, .91f, 1.17f, interior );
            emit( x - .058f, z - side * .30f, .014f, .20f, .94f, 1.14f,
                  { .49f, .55f, .58f } );
        }
        return true;
    }
    if( part.id.find( "solar_panel" ) != std::string::npos ) {
        // Conversion to a grid appliance uses a flat panel, never a generic
        // engine/roof box. Ordinary vehicle-mounted panels sit on the roof.
        const bool appliance = part.id.find( "ap_" ) == 0;
        const float base = appliance ? .10f : profile.enclosed ? 1.44f + roof_rise : .65f;
        if( !appliance && profile.enclosed ) {
            const auto it = profile.cells.find( {part.mount_x, part.mount_y} );
            if( it != profile.cells.end() && it->second.frame && !it->second.broken_frame &&
                !it->second.door && !it->second.window ) {
                // Rack feet sit on the actual roof or the exposed rear deck.
                const float foot = it->second.roof && !it->second.broken_roof ? base - .03f : .33f;
                for( const float side : { -.385f, .385f } ) {
                    emit( x, z + side, .06f, .05f, foot, base, metal );
                }
            }
        }
        emit( x, z, .96f, .90f, base, base + .055f, metal );
        const color3 cells{ .055f * damage, .14f * damage, .29f * damage };
        for( int row = 0; row < 4; ++row ) {
            for( int col = 0; col < 6; ++col ) {
                emit( x - .375f + col * .15f, z - .315f + row * .21f,
                        .139f, .195f, base + .055f, base + .064f, cells );
            }
        }
        return true;
    }
    switch( part.kind ) {
        case role::frame: {
            if( profile.enclosed ) {
                // One coherent body shell draws the vehicle floor instead
                // of repeated tile-sized slabs poking out on every side.
                if( part.broken ) {
                    emit( x, z, .87f, .085f, .16f, .25f, metal );
                    emit( x, z, .085f, .87f, .16f, .25f, metal );
                }
            } else {
                // Extend rails only to adjacent intact mounts. The old
                // fixed .83 spans left a gap at every chassis joint.
                const auto joins = [&]( int dx, int dz ) {
                    const auto other = profile.cells.find( {part.mount_x + dx, part.mount_y + dz} );
                    return !part.broken && other != profile.cells.end() && other->second.frame &&
                           !other->second.broken_frame ? .5f : .415f;
                };
                const float back = joins( -1, 0 ), front = joins( 1, 0 );
                const float left = joins( 0, -1 ), right = joins( 0, 1 );
                emit( x + ( front - back ) * .5f, z, back + front, .095f, .19f, .28f, metal );
                emit( x, z + ( right - left ) * .5f, .095f, left + right, .19f, .28f, metal, art );
                if( !part.broken ) {
                    emit( x, z, .17f, .17f, .28f, .297f, shade_paint( metal, .68f ) );
                }
            }
            break;
        }
        case role::roof:
            if( profile.enclosed && !part.broken ) {
                // The shell renders a connected roof using the same tinted
                // native texture for all mounted roof cells.
                break;
            }
            if( part.broken ) {
                // A collapsed roof keeps only remaining rails, not an
                // undamaged opaque plate floating above a wreck.
                emit( x, z - .39f, .97f, .16f, 1.26f + roof_rise, 1.39f + roof_rise, metal );
                emit( x - .39f, z, .16f, .92f, 1.26f + roof_rise, 1.39f + roof_rise, metal, art );
            } else {
                emit( x, z, .99f, .96f, 1.31f, 1.43f, paint, art );
            }
            break;
        case role::seat:
            emit( x, z, .66f, .62f, .31f, .54f, interior, art );
            if( !part.broken ) {
                emit( x - .25f, z, .13f, .64f, .49f, 1.03f, interior );
            }
            break;
        case role::engine:
            // Under a vehicle's native roof/hood the engine exists but is
            // not an extra block exposed on top of the painted car bonnet.
            emit( x, z, .70f, .63f, .26f, part.broken ? .49f : .64f, metal,
                    profile.enclosed ? std::nullopt : art );
            break;
        case role::cargo: {
            // Cargo under a native closed vehicle's bonnet/trunk is real,
            // but it must not pop through the painted car's exterior as
            // separate gray boxes. Exposed pickup cargo stays visible.
            const auto cell = profile.cells.find( {part.mount_x, part.mount_y} );
            const bool enclosed_bay = profile.enclosed && cell != profile.cells.end() &&
                                      ( cell->second.body || cell->second.roof );
            emit( x, z, .76f, .77f, .32f, enclosed_bay ? .48f : .56f, paint, art );
            break;
        }
        case role::body:
            // Fully integrated into the native outer shell (side panels and
            // hood). Do NOT add an unpainted cube per halfboard / hatch.
            if( !profile.enclosed ) {
                emit( x, z, .90f, .90f, .31f, .58f, paint, art );
            }
            break;
        case role::other:
            // Radio, horn, dashboard, sensors and batteries mounted inside
            // an enclosed car must not form an exposed row of gray cubes.
            // An unfamiliar mod part without an enclosure still receives a
            // compact visible module rather than silently disappearing.
            if( !profile.enclosed ) {
                emit( x, z, .48f, .46f, .29f, part.broken ? .39f : .50f,
                        metal, art );
            }
            break;
        default:
            return false;
    }
    return true;
}

template<typename Box>
void emit_door( const part_view &part, const color3 &coating, const color3 &metal,
                const panel_pose &panel, const Box &box, float rise )
{
    const float outward = panel.outward;
    const bool sliding = rise > 0.f && part.id == "door_sliding";
    const float handle_x = -.23f * ( panel.along_x && !sliding ? 1.f : outward );
    if( rise > 0.f && part.open && part.id == "door_shutter" ) {
        const float fraction = part.visual_open_fraction >= 0.f ? part.visual_open_fraction : 1.f;
        const float bottom = .35f + fraction * ( 1.27f + rise - .35f );
        if( bottom < 1.27f + rise ) {
            box( 0, 0, .955f, .082f, bottom, 1.27f + rise, coating );
        }
        for( float y = bottom + .14f; y < 1.27f + rise; y += .145f ) {
            box( 0, outward * .047f, .91f, .014f, y, y + .017f, metal );
        }
        box( 0, 0, .955f, .15f, 1.27f + rise, 1.39f + rise, coating );
        return;
    }
    if( part.broken ) {
        box( -.12f, 0, .58f, .085f, .33f, .52f, coating );
        box( -.26f, -.024f, .18f, .09f, .52f, .65f, coating );
        box( -.34f, -.045f, .075f, .09f, .58f, .87f, metal );
    } else if( rise > 0.f && !part.glazed_door ) {
        const float top = upright_wall( &part ) ? 1.37f + rise : .95f;
        box( 0, 0, .94f, .082f, .35f, top, coating );
        emit_door_handle( box, handle_x, 0.f, .05f, outward );
    } else {
        // In CDDA doors typically ALSO have WINDOW. That is an
        // upper transparent opening, not a full-height glass box.
        box( 0, 0, .86f, .10f, .34f, .88f, coating );
        box( 0, 0, .86f, .10f, 1.21f + rise, 1.29f + rise, coating );
        box( -.41f, 0, .07f, .10f, .87f, 1.28f + rise, coating );
        box( .41f, 0, .07f, .10f, .87f, 1.28f + rise, coating );
        emit_door_handle( box, handle_x, 0.f, .05f, outward );
    }
}

template<typename Box>
void emit_side_window( const color3 &glass_frame, const Box &box )
{
    box( 0, 0, .84f, .09f, .79f, .86f, glass_frame );
    box( -.40f, 0, .07f, .09f, .85f, 1.33f, glass_frame );
    box( .40f, 0, .07f, .09f, .85f, 1.33f, glass_frame );
    box( 0, 0, .84f, .09f, 1.28f, 1.35f, glass_frame );
}

template<typename Box, typename Sticker>
void emit_armor( const part_view &part, const color3 &metal,
                 const std::optional<fp3d_materials::uv_rect> &art, const Box &box,
                 const Sticker &sticker )
{
    if( part.broken ) {
        box( -.20f, 0, .35f, .13f, .35f, .95f, metal, art );
    } else {
        box( 0, 0, .88f, .13f, .30f, 1.15f, metal );
        sticker( art, .82f, .35f, 1.09f );
    }
}

bool has_glazing( const part_view &part )
{
    return !part.broken &&
           ( part.kind == role::window || ( part.kind == role::door && part.glazed_door ) );
}

// Co-mounted glazing follows the opening door; inferred compact-car glass
// uses the same visual-only rule as the closed cabin.
bool moving_door_glass( const shell_profile &profile, const silhouette &shape,
                        const part_view &part )
{
    if( part.kind != role::door || !part.open || part.broken || part.id == "door_shutter" ) {
        return false;
    }
    if( part.glazed_door ) {
        return true;
    }
    const auto it = profile.cells.find( { part.mount_x, part.mount_y } );
    if( it == profile.cells.end() || it->second.window_broken ) {
        return false;
    }
    return it->second.window || ( shape.usable && shape.roof_rise <= 0.f &&
           shape.front_glass_row && part.mount_x >= shape.roof_x_min &&
           part.mount_x <= shape.roof_x_max &&
           cabin_roof_supports( profile, shape, part.mount_x, part.mount_y ) );
}

bool shell_covers( const vehicle_view &v, const shell_profile &profile,
                   const silhouette &shape, const part_view &part )
{
    const auto row = shape.rows.find( part.mount_x );
    if( row == shape.rows.end() || part.mount_y < row->second.first ||
        part.mount_y > row->second.second ) {
        return false;
    }
    const bool edge = part.mount_y == row->second.first || part.mount_y == row->second.second;
    const bool cabin = part.mount_x >= shape.roof_x_min && part.mount_x <= shape.roof_x_max;
    switch( part.kind ) {
        case role::frame:
            return true;
        case role::roof:
            return !part.broken;
        case role::body:
            return upright_end_part( shape, part ) || edge || ( !cabin && !part.broken );
        case role::armor:
            // Plating on a connected native frame is integrated into its
            // existing surface; do not add a second vertical plate that
            // blocks doors, glass or passenger seats.
            return part.id == "plating_military" || part.id == "plating_steel" ||
                   ( shape.front_glass_row == part.mount_x &&
                     profile.cells.at( {part.mount_x, part.mount_y} ).window );
        case role::window:
        case role::door:
            if( part.open || ( part.glazed_door && part.kind == role::door && !cabin &&
                               !end_glass( v, profile, shape, part ) ) ) {
                return false;
            }
            return upright_end_part( shape, part ) || end_glass( v, profile, shape, part ).has_value() ||
                   ( edge && ( part.kind == role::door || ( cabin &&
                               has_visual_side_glass( profile, shape, part.mount_x, part.mount_y ) ) ) ) ||
                   ( part.kind == role::door && !part.glazed_door && !cabin && !part.broken );
        case role::light:
            return ( part.mount_x == shape.x_max && part.id.find( "head" ) != std::string::npos ) ||
                   ( part.mount_x == shape.x_min && ( part.id.find( "tail" ) != std::string::npos ||
                     part.id.find( "brake" ) != std::string::npos ) );
        default:
            return false;
    }
}

bool lateral_windshield( const silhouette &shape, const part_view &part )
{
    return part.variant.find( "vertical" ) != std::string::npos ||
           ( shape.roof_rise > 0.f && part.mount_x <= shape.roof_x_max &&
             part.mount_x != shape.x_min && part.variant.find( "_edge" ) != std::string::npos );
}

glass_quad modular_glass_quad( const vehicle_view &v, const part_view &part, float rise = 0.f,
                              bool lateral = false )
{
    const float x = static_cast<float>( part.mount_x - v.pivot_x );
    const float z = static_cast<float>( part.mount_y - v.pivot_y );
    if( !lateral && part.kind == role::window && part.id.find( "windshield" ) != std::string::npos ) {
        return { { { x + .38f, .90f, z - .42f }, { x + .38f, .90f, z + .42f },
                   { x - .36f, 1.32f + rise, z + .42f }, { x - .36f, 1.32f + rise, z - .42f } } };
    }
    const panel_transform transform( v, part, rise > 0.f );
    const auto corner = [&]( float side, float height ) -> point3 {
        return transform.position( { side, height, 0.f } );
    };
    const bool door = part.kind == role::door;
    const float edge = door ? .39f : .38f;
    const float lower = door ? .88f : .85f;
    const float upper = ( door ? 1.24f : 1.30f ) + rise;
    return { corner( -edge, lower ), corner( edge, lower ),
             corner( edge, upper ), corner( -edge, upper ) };
}

// Freestanding windscreens (boats, open frames, damaged cabins) use the
// same contiguous-run rule as a complete vehicle. Emit only at the first
// surviving mount, with no sprite borders across the field of view.
bool standalone_windshield( const silhouette &shape, const part_view &p )
{
    return p.kind == role::window && p.id.find( "windshield" ) != std::string::npos &&
           !lateral_windshield( shape, p );
}

std::optional<glass_quad> standalone_run( const vehicle_view &v, const shell_profile &profile,
        const silhouette &shape, const part_view &part )
{
    const auto fitted = [&]( int z ) {
        const auto it = profile.cells.find( {part.mount_x, z} );
        if( it == profile.cells.end() || !it->second.window_art || it->second.door_open ) {
            return false;
        }
        const auto &p = *it->second.window_art;
        return !p.open && !p.broken && standalone_windshield( shape, p ) &&
               ( !shape.usable || shape.aircraft || !shell_covers( v, profile, shape, p ) );
    };
    if( !fitted( part.mount_y ) || fitted( part.mount_y - 1 ) ) {
        return std::nullopt;
    }
    auto pane = modular_glass_quad( v, part, shape.rise_at( part.mount_x ) );
    int last = part.mount_y;
    while( fitted( last + 1 ) ) {
        ++last;
    }
    pane[1].z += last - part.mount_y;
    pane[2].z = pane[1].z;
    return pane;
}

std::array<float, 4> modular_glass_tint( bool textured )
{
    return textured ? std::array<float, 4>{ .90f, .93f, 1.f, .35f } :
           std::array<float, 4>{ .32f, .49f, .54f, .33f };
}


bool in_view( const vehicle_view &v, const fp3d_snapshot::scene_snapshot &scene,
              const fp3d_camera::frustum &view, fp3d_camera::offset camera )
{
    const tripoint_rel_ms rel = v.origin - scene.origin;
    // The bounding radius is independent of camera direction. Compare each
    // part's squared mount distance and take only one square root per car,
    // instead of one hypot() for every part on every 3D frame.
    float farthest_mount_squared = 0.0f;
    for( const part_view &part : v.parts ) {
        const float dx = float( part.mount_x - v.pivot_x );
        const float dy = float( part.mount_y - v.pivot_y );
        const float rotor = part.broken ? 0.f : rotor_radius( part );
        const float distance_squared = dx * dx + dy * dy;
        if( rotor > 0.f ) {
            const float reach = std::sqrt( distance_squared ) + rotor;
            farthest_mount_squared = std::max( farthest_mount_squared, reach * reach );
        } else {
            farthest_mount_squared = std::max( farthest_mount_squared, distance_squared );
        }
    }
    const float extent = std::sqrt( farthest_mount_squared ) + 1.8f;
    return view.contains( rel.x() + v.root_offset[0] - camera.x,
                          rel.z() * fp3d_camera::floor_height + v.grade.lift + .73f - fp3d_camera::eye_height,
                          rel.y() + v.root_offset[1] - camera.y, extent );
}


std::vector<const vehicle_view *> visible_glass_vehicles(
    const fp3d_snapshot::scene_snapshot &scene, const fp3d_camera::frustum &view,
    fp3d_camera::offset camera )
{
    std::vector<const vehicle_view *> visible;
    for( const vehicle_view &v : scene.vehicles ) {
        if( in_view( v, scene, view, camera ) &&
            std::any_of( v.parts.begin(), v.parts.end(), has_glazing ) ) {
            visible.push_back( &v );
        }
    }
    const auto distance = [&]( const vehicle_view *v ) {
        const auto p = v->origin - scene.origin;
        const float x = p.x() + v->root_offset[0] - camera.x;
        const float z = p.y() + v->root_offset[1] - camera.y;
        const float y = p.z() * fp3d_camera::floor_height + v->grade.lift - fp3d_camera::eye_height;
        return x * x + y * y + z * z;
    };
    std::sort( visible.begin(), visible.end(), [&]( const auto *a, const auto *b ) {
        return distance( a ) > distance( b );
    } );

    return visible;
}

} // namespace

std::vector<door_bounds> open_door_bounds( const vehicle_view &car )
{
    const auto open = []( const part_view &p ) {
        return p.kind == role::door && p.open && !p.hidden && !p.broken;
    };
    if( std::none_of( car.parts.begin(), car.parts.end(), open ) ) {
        return {};
    }
    const auto profile = build_shell( car );
    const auto shape = build_silhouette( car, profile );
    const float scale = profile.enclosed ? enclosed_cab_vertical_scale : 1.f;
    std::optional<aircraft::airframe> air;
    if( shape.aircraft ) {
        air.emplace( car, profile );
    }
    std::vector<door_bounds> result;
    for( const auto &part : car.parts ) {
        if( !open( part ) ) {
            continue;
        }
        // Use the renderer's actual pivot, slide direction and shell height.
        // A small thickness lets a top-down pointer hit the edge of a pane.
        const auto fit = [&]( const point3 &a, const point3 &b, const auto &points ) {
            const float width = std::hypot( b.x - a.x, b.z - a.z );
            if( width < .001f ) {
                return;
            }
            const float dx = ( b.x - a.x ) / width, dz = ( b.z - a.z ) / width;
            const float x = a.x * dx + a.z * dz, z = a.z * dx - a.x * dz;
            door_bounds box{ part.index, dx, dz, x, x, z, z, a.y * scale, a.y * scale };
            points( [&]( const point3 &p ) {
                const float u = p.x * dx + p.z * dz, v = p.z * dx - p.x * dz;
                box.left = std::min( box.left, u - .02f );
                box.right = std::max( box.right, u + .02f );
                box.near_z = std::min( box.near_z, v - .04f );
                box.far_z = std::max( box.far_z, v + .04f );
                box.bottom = std::min( box.bottom, p.y * scale );
                box.top = std::max( box.top, p.y * scale );
            } );
            result.push_back( box );
        };
        if( air && air->covers( part ) ) {
            const auto &row = air->rows.at( part.mount_x );
            const auto a = air->joint( part.mount_x ), b = air->joint( part.mount_x + 1 );
            for( int side : { 0, 1 } ) {
                if( ( side ? row.hi : row.lo ) != part.mount_y ) {
                    continue;
                }
                const auto move = [&]( point3 p ) {
                    return aircraft::door_point( p, &part, b, side );
                };
                fit( move( a[2][side] ), move( b[2][side] ), [&]( const auto &add ) {
                    for( int k : { 1, 2, 3 } ) {
                        add( move( a[k][side] ) );
                        add( move( b[k][side] ) );
                    }
                } );
            }
            continue;
        }
        const float rise = shape.rise_at( part.mount_x );
        const panel_transform panel( car, part, rise > 0.f );
        auto leaf = part;
        leaf.glazed_door |= moving_door_glass( profile, shape, part );
        // Accumulate the boxes used for the panel and its handle. Roll-up
        // shutters leave only the raised housing above the opening.
        const float top = rise > 0 && part.id == "door_shutter" ? 1.27f + rise : .35f;
        fit( panel.position( { 0, top, 0 } ), panel.position( { 1, top, 0 } ), [&]( const auto &add ) {
            emit_door( leaf, {}, {}, panel.panel, [&]( float x, float z, float w, float d,
            float lo, float hi, const color3 & ) {
                add( panel.position( { x - w * .5f, lo, z - d * .5f } ) );
                add( panel.position( { x + w * .5f, hi, z + d * .5f } ) );
            }, rise );
        } );
    }
    return result;
}

bool interior::pick_bounds( const vehicle_view &car, const part_view &part, bounds &size,
                            float &offset_x, float &offset_z )
{
    const auto kind = identify( part.id );
    if( kind == fitting::none || uses_compact_cart_parts( car ) ||
        ( ( kind == fitting::planks || kind == fitting::wooden_box ) &&
          ( has_cart_part( car, "yoke_harness" ) || has_cart_part( car, "reins_tackle" ) ) ) ) {
        return false;
    }
    size = dimensions( kind, part.id, part.broken );
    if( kind == fitting::locker || kind == fitting::bench || kind == fitting::table ||
        kind == fitting::workbench || kind == fitting::workshop || kind == fitting::kitchen ||
        kind == fitting::fridge || kind == fitting::freezer || kind == fitting::washer ||
        kind == fitting::dishwasher ) {
        const auto side = panel_at( car, part );
        if( !side.along_x ) {
            std::swap( size.width, size.depth );
        }
        if( kind == fitting::locker ) {
            offset_x = .15f * side.nx;
            offset_z = .15f * side.nz;
        }
    }
    return true;
}

bool is_rolling_trash_can( const vehicle_view &vehicle )
{
    const auto bin = std::find_if( vehicle.parts.begin(), vehicle.parts.end(),
    []( const part_view & part ) {
        return part.id == "integrated_trashcan";
    } );
    return bin != vehicle.parts.end() && std::all_of( vehicle.parts.begin(), vehicle.parts.end(),
    [&]( const part_view & part ) {
        return part.mount_x == bin->mount_x && part.mount_y == bin->mount_y;
    } );
}

static bool same_vehicle_body( const vehicle_view &a, const vehicle_view &b )
{
    const auto vehicle_key = []( const vehicle_view &v ) {
        return std::tie( v.origin, v.name, v.angle_degrees, v.pivot_x, v.pivot_y, v.real_parts,
                         v.velocity_vmi, v.steering_degrees, v.engine_running, v.continuous, v.root_offset,
                         v.grade.lift, v.grade.sx, v.grade.sz );
    };
    const auto part_key = []( const part_view &p ) {
        return std::tie( p.index, p.mount_x, p.mount_y, p.native_position, p.id, p.variant, p.looks_like,
                         p.kind, p.broken, p.open, p.glazed_door, p.hidden, p.health,
                         p.visual_open_fraction, p.enabled );
    };
    return vehicle_key( a ) == vehicle_key( b ) && a.parts.size() == b.parts.size() &&
           std::equal( a.parts.begin(), a.parts.end(), b.parts.begin(),
    [&]( const auto &p, const auto &q ) { return part_key( p ) == part_key( q ); } );
}

gpu_vehicle_counts append_gpu_vehicle_geometry( const fp3d_snapshot::scene_snapshot &scene,
                            const fp3d_camera::pose &,
                            const fp3d_gpu_camera_math::matrix4 &, int, int,
                            fp3d_geometry::mesh &mesh,
                            std::vector<fp3d_geometry::draw_range> &ranges,
                            const tripoint_abs_ms *highlighted_cargo,
                            std::vector<gpu_vehicle_draw_group> *groups,
                            std::uint64_t animation_ms,
                            const fp3d_camera::offset *rider_visual,
                            gpu_body_visibility *camera_visibility,
                            const gpu_body_visibility::visibility_test &body_hidden )
{
    // Render-thread phase history: integrate elapsed time, not absolute
    // clock times multiplied by current speed. Never alter native physics.
    struct animation_state {
        std::uint64_t tick = 0;
        double distance = 0.0;
        float rotor = 0.f;
        float steering = 0.f;
        int velocity = 0;
        bool running = false;
    };
    static thread_local std::unordered_map<std::uintptr_t, animation_state> history;
    if( animation_ms ) {
        for( auto it = attachment_poses.begin(); it != attachment_poses.end(); ) {
            if( animation_ms < it->second.tick || animation_ms - it->second.tick > 1000 ) {
                it = attachment_poses.erase( it );
            } else {
                ++it;
            }
        }
        for( auto it = door_poses.begin(); it != door_poses.end(); ) {
            if( animation_ms < it->second.last_seen || animation_ms - it->second.last_seen > 1000 ) {
                it = door_poses.erase( it );
            } else {
                ++it;
            }
        }
        for( auto it = visual_poses.begin(); it != visual_poses.end(); ) {
            if( animation_ms < it->second.last_seen || animation_ms - it->second.last_seen > 1000 ) {
                it = visual_poses.erase( it );
            } else {
                ++it;
            }
        }
        for( auto it = history.begin(); it != history.end(); ) {
            if( animation_ms < it->second.tick || animation_ms - it->second.tick > 5000 ) {
                it = history.erase( it );
            } else {
                ++it;
            }
        }
    }
    gpu_vehicle_counts counts;
    if( camera_visibility ) {
        ++camera_visibility->frame;
        for( auto it = camera_visibility->entries.begin(); it != camera_visibility->entries.end(); ) {
            if( camera_visibility->frame - it->second.last_frame > 32 ) {
                it = camera_visibility->entries.erase( it );
            } else {
                ++it;
            }
        }
    }
    std::vector<fp3d_geometry::draw_range> per_vehicle;
    for( const auto &native : scene.vehicles ) {
        const auto animated = animated_doors( native, animation_ms );
        const auto &v = animated ? *animated : native;
        animation_state motion;
        const float target = std::clamp( std::remainder( v.steering_degrees, 360.f ), -30.f, 30.f );
        motion.steering = target;
        if( animation_ms && v.render_identity ) {
            auto &state = history[v.render_identity];
            if( state.tick && animation_ms >= state.tick ) {
                const auto dt = std::min<std::uint64_t>( animation_ms - state.tick, 100 );
                state.distance += static_cast<double>( dt ) * state.velocity * .0000044704;
                if( state.running ) {
                    state.rotor = std::fmod( state.rotor + dt * .019f, 2.f * pi );
                }
                state.steering += ( target - state.steering ) *
                                  std::min( 1.f, static_cast<float>( dt ) / 90.f );
            } else {
                state.steering = target;
            }
            state.tick = animation_ms;
            state.velocity = v.velocity_vmi;
            state.running = v.engine_running;
            motion = state;
        }
        const auto visual = vehicle_visual_pose( v, scene, animation_ms, rider_visual );
        constexpr size_t max_cached_bodies = 96;
        const bool can_cache_body = camera_visibility && !animated && v.render_identity &&
                                    !highlighted_cargo && !scene.rider && !rider_visual &&
                                    !v.velocity_vmi && !v.engine_running &&
                                    ( v.continuous || ( visual.x == 0.f && visual.z == 0.f &&
                                                        visual.heading == 0.f ) ) &&
                                    v.parts.size() >= 12 && v.parts.size() <= 768 &&
                                    std::none_of( v.parts.begin(), v.parts.end(), []( const auto &part ) {
            return part.enabled || part.visual_open_fraction >= 0.f;
        } );
        bool reuse_bounds = false;
        if( camera_visibility ) {
            auto previous = camera_visibility->entries.find( v.render_identity );
            if( previous != camera_visibility->entries.end() ) {
                auto &entry = previous->second;
                reuse_bounds = can_cache_body && entry.atlas_revision == fp3d_materials::revision() &&
                               entry.wheel_distance == motion.distance && entry.steering == motion.steering &&
                               entry.rotor == motion.rotor && same_vehicle_body( entry.source, v );
                if( reuse_bounds ) {
                    entry.last_frame = camera_visibility->frame;
                    auto bounds = entry.bounds;
                    const auto shift = entry.scene_origin - scene.origin;
                    const std::array<float, 3> translate{ static_cast<float>( shift.x() ),
                        shift.z() * fp3d_camera::floor_height, static_cast<float>( shift.y() )
                    };
                    for( size_t i = 0; i < translate.size(); ++i ) {
                        bounds.min[i] += translate[i];
                        bounds.max[i] += translate[i];
                    }
                    if( body_hidden && body_hidden( bounds ) ) {
                        ++counts.camera_skipped_bodies;
                        continue;
                    }
                } else {
                    camera_visibility->entries.erase( previous );
                }
            }
        }
        fp3d_geometry::primitive_mesh_sink sink( mesh, groups ? per_vehicle : ranges );
        sink.highlight( highlighted_cargo && std::any_of( v.parts.begin(), v.parts.end(),
        [&]( const part_view &part ) {
            return part.native_position == *highlighted_cargo;
        } ) );
        const auto first = mesh.vertices.size();
        const auto profile = build_shell( v );
        const bool rolling_trash_can = is_rolling_trash_can( v );
        const auto hull = installed_boat_hull( v );
        const bool boat = !hull.empty();
        const bool rail = std::any_of( v.parts.begin(), v.parts.end(), rail_wheel_part );
        const silhouette shape = build_silhouette( v, profile );
        const bool aircraft = shape.aircraft;
        const bool amphibious = boat && std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.kind == role::wheel;
        } );
        const bool forklift = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.id == "forklift_fork" || p.id == "counterweight";
        } );
        const bool compact_cart = !aircraft && !rail && !boat && !forklift && !rolling_trash_can && !profile.enclosed && !profile.pedal_cycle &&
                                  uses_compact_cart_parts( v );
        const bool utility_cart = !aircraft && !rail && !boat && !forklift && !compact_cart && uses_open_utility_cart_parts( v );
        const bool connected_shell = shape.usable && !utility_cart;
        const bool tractor = std::any_of( v.parts.begin(), v.parts.end(), farm_implement ) &&
                             std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.kind == role::wheel && p.id == "wheel_wide_or";
        } );
        const bool wagon = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.kind == role::frame && p.id == "frame_wood";
        } ) && std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &p ) {
            return p.id == "yoke_harness" || p.id == "reins_tackle";
        } );
        const auto trike = connected_shell || rail || aircraft ? std::nullopt : reverse_trike_centerline( v );
        const auto motorcycle = aircraft || rail || boat || profile.enclosed || profile.pedal_cycle ? std::nullopt :
                                trike ? trike : motorcycle_centerline( v );
        const bool scooter = motorcycle && std::any_of( v.parts.begin(), v.parts.end(),
        []( const part_view &part ) {
            return ( part.id == "saddle" && part.variant == "scooter" ) ||
                   ( part.kind == role::wheel && part.variant.find( "scooter_" ) == 0 );
        } );
        const bool inline_fork = motorcycle && std::any_of( v.parts.begin(), v.parts.end(),
        [&]( const part_view &part ) {
            return part.mount_y == *motorcycle && part.id == "wheel_mount_light_steerable";
        } );
        shell_profile modular = profile;
        modular.enclosed = false;
        modular.centerline_motorcycle_cabin = false;
        const auto emit = [&]( float x, float z, float width, float depth, float bottom, float top,
        const color3 &color, const std::optional<fp3d_materials::uv_rect> &decal = std::nullopt ) {
            // Small freestanding modules, cushions and equipment cases get
            // a chamfered lid. Keep flush structural tiles and decals intact.
            if( !decal && width >= .28f && depth >= .25f && width < .94f && depth < .94f &&
                top - bottom >= .12f ) {
                const float r = std::min( .045f, ( top - bottom ) * .19f );
                const float w = width * .5f, d = depth * .5f;
                const auto corners = [&]( float inset, float y ) {
                    return std::array<point3, 4>{ {
                        {x - w + inset, y, z - d + inset}, {x - w + inset, y, z + d - inset},
                        {x + w - inset, y, z + d - inset}, {x + w - inset, y, z - d + inset}
                    } };
                };
                const auto base = corners( 0, bottom ), rim = corners( 0, top - r ), lid = corners( r, top );
                for( int i = 0; i < 4; ++i ) {
                    const int j = ( i + 1 ) % 4;
                    emit_painted_quad( sink, base[i], base[j], rim[j], rim[i], color );
                    emit_painted_quad( sink, rim[i], rim[j], lid[j], lid[i], shade_paint( color, 1.06f ) );
                }
                emit_painted_quad( sink, lid[0], lid[1], lid[2], lid[3], color );
                emit_painted_quad( sink, base[3], base[2], base[1], base[0], color );
            } else {
                fp3d_geometry::vehicle_cuboid( sink, x, z, width, depth, bottom, top, color, decal );
            }
        };
        const auto lamp = [&]( const part_view &part, float x, float z, float width, float depth,
                              float bottom, float top ) {
            const bool red = part.id.find( "tail" ) != std::string::npos ||
                             part.id.find( "brake" ) != std::string::npos ||
                             part.id.find( "light_red" ) != std::string::npos;
            const bool blue = part.id.find( "light_blue" ) != std::string::npos;
            const color3 lens = part.broken ? color3{ .12f, .12f, .12f } :
                                red ? color3{ .73f, .11f, .09f } :
                                blue ? color3{ .11f, .31f, .76f } : color3{ .89f, .85f, .69f };
            const bool powered = !part.broken && std::any_of( scene.lights.begin(), scene.lights.end(),
            [&]( const auto &light ) {
                return light.position == part.native_position && light.source == part.id;
            } );
            sink.unlit( powered );
            emit( x, z, width, depth, bottom, top, lens );
            sink.unlit( false );
        };
        const auto quad = [&]( const point3 &a, const point3 &b, const point3 &c,
                               const point3 &d, const color3 &paint ) {
            emit_painted_quad( sink, a, b, c, d, paint );
        };
        const auto bike_beam = [&]( const point3 &a, const point3 &b, float thickness, const color3 &paint ) {
            cabin_frame_beam( quad, a, b, thickness, paint );
        };
        const auto wheel_phase = [&]( float radius, bool broken ) {
            return animation_ms && !broken ? static_cast<float>( std::fmod( -motion.distance / radius,
                   2.0 * pi ) ) : 0.f;
        };
        const auto bike_wheel = [&]( float x, float z, float radius, float half_width, bool broken ) {
            emit_bicycle_wheel( sink, x, z, radius, half_width, broken, bike_beam, emit,
                                wheel_phase( radius, broken ) );
        };
        if( boat ) {
            sink.actor_roof_occluder( false );
            emit_boat_hull( v, hull, amphibious, connected_shell, emit, quad, bike_beam );
            counts.modular_parts += static_cast<unsigned>( hull.size() );
        }
        if( rail ) {
            emit_rail_body( v, profile, shape, emit, bike_beam );
        }
        const auto finish = cabin::current_finish();
        std::optional<aircraft::airframe> air;
        if( aircraft ) {
            air.emplace( v, profile );
            aircraft::emit_shell<false>( *air, quad, bike_beam,
            []( const glass_quad & ) {}, [&]( bool roof ) { sink.actor_roof_occluder( roof ); } );
            aircraft::emit_surfaces( *air, quad, bike_beam, motion.rotor );
            counts.connected_shells += !air->rows.empty();
        } else if( connected_shell ) {
            const auto panel_seam = [&]( const point3 &a, const point3 &b, const color3 &paint ) {
                cabin_frame_beam( quad, a, b, .018f, paint );
            };
            emit_closed_silhouette( v, profile, shape, emit, quad, panel_seam, lamp,
            [&]( bool roof ) { sink.actor_roof_occluder( roof ); } );
            ++counts.connected_shells;
        }
        for( const auto &part : v.parts ) {
            if( rotor_radius( part ) > 0.f ) {
                sink.actor_roof_occluder( false );
                emit_aircraft_rotor( v, part, emit, bike_beam, quad, part.broken ? 0.f : motion.rotor );
                ++counts.modular_parts;
                continue;
            }
            if( air && part.id.find( "engine_turbine_" ) == 0 ) {
                sink.actor_roof_occluder( false );
                aircraft::emit_turbine( *air, part, quad, emit );
                ++counts.modular_parts;
                continue;
            }
            // A fitted locker is also a body panel. Dispatch its inside
            // before the shell absorbs the native skin. Carts and wagons
            // retain their bespoke low chassis and loading heights.
            const auto fitting = interior::identify( part.id );
            if( fitting != interior::fitting::none && !compact_cart && !utility_cart &&
                !( wagon && ( fitting == interior::fitting::wooden_box ||
                              fitting == interior::fitting::planks ) ) ) {
                sink.actor_roof_occluder( false );
                cabin::emit_fitting( v, part, fitting, finish, emit, bike_beam );
                ++counts.modular_parts;
                continue;
            }
            if( air && air->covers( part ) ) {
                continue;
            }
            if( boat && !amphibious && connected_shell && part.kind == role::roof && !part.broken &&
                shape.rows.count( part.mount_x ) ) {
                // Real eave stanchions on open-sided cabins, never across
                // entrance leaves, windows or the helmsman's viewing area.
                const auto &row = shape.rows.at( part.mount_x );
                const auto &c = profile.cells.at( {part.mount_x, part.mount_y} );
                const bool left = part.mount_y == row.first;
                if( ( left || part.mount_y == row.second ) && c.halfboard && !c.body_broken &&
                    !c.window && !c.door &&
                    ( part.mount_x == shape.roof_x_min || part.mount_x == shape.roof_x_max ||
                      part.mount_x % 2 == 0 ) ) {
                    const float x = part.mount_x - v.pivot_x;
                    const float z = native_side_at_row( v, shape, part.mount_x, !left );
                    bike_beam( {x, .56f, z}, {x, 1.37f + shape.roof_rise,
                               native_roof_edge_at_row( v, profile, shape, part.mount_x, !left )},
                               .086f, { .43f, .29f, .16f } );
                }
            }
            if( boat_hull_part( part ) ) {
                continue;
            }
            if( boat && !connected_shell && part.kind == role::frame ) {
                const auto fitted = hull.find( {part.mount_x, part.mount_y} );
                if( fitted != hull.end() && !fitted->second->broken ) {
                    continue;
                }
            }
            if( part.kind == role::window && native_door_open( profile, part.mount_x, part.mount_y ) ) {
                continue;
            }
            if( !part.broken && part.health < .55f &&
                ( part.kind == role::window || ( part.kind == role::door && part.glazed_door ) ) ) {
                // Keep damaged glass translucent; draw fine stress fractures
                // directly in the actual pane plane. Fully broken glazing
                // still leaves the existing real opening.
                sink.actor_roof_occluder( false );
                const bool tall = lateral_windshield( shape, part );
                auto pane = modular_glass_quad( v, part, shape.rise_at( part.mount_x ), tall );
                if( connected_shell ) {
                    if( const auto end = end_glass( v, profile, shape, part ) ) {
                        pane = *end;
                    } else if( shape.rows.count( part.mount_x ) &&
                               has_visual_side_glass( profile, shape, part.mount_x, part.mount_y ) ) {
                        const auto row = shape.rows.at( part.mount_x );
                        const bool right = part.mount_y == row.second;
                        if( right || part.mount_y == row.first ) {
                            const float x = part.mount_x - v.pivot_x;
                            const float outside = native_side_at_row( v, shape, part.mount_x, right );
                            const float inside = native_roof_edge_at_row( v, profile, shape, part.mount_x, right );
                            const float upper = 1.36f + shape.rise_at( part.mount_x );
                            pane = {{ {x - .445f, .82f, outside}, {x + .445f, .82f, outside},
                                      {x + .445f, upper, inside}, {x - .445f, upper, inside} }};
                        }
                    }
                }
                const auto at = [&]( float u, float t ) {
                    const auto mix = [&]( float a, float b, float c, float d ) {
                        return ( a + ( b - a ) * u ) * ( 1.f - t ) + ( d + ( c - d ) * u ) * t;
                    };
                    return point3{mix( pane[0].x, pane[1].x, pane[2].x, pane[3].x ),
                                  mix( pane[0].y, pane[1].y, pane[2].y, pane[3].y ),
                                  mix( pane[0].z, pane[1].z, pane[2].z, pane[3].z )};
                };
                const color3 fracture{ .64f, .69f, .72f };
                const point3 center = at( .42f, .44f );
                for( const auto &uv : std::array<std::array<float, 2>, 5>{{
                         {{.09f, .13f}}, {{.70f, .08f}}, {{.91f, .60f}},
                         {{.62f, .91f}}, {{.14f, .83f}}
                     }} ) {
                    const auto mid = at( ( uv[0] + .42f ) * .5f + .045f, ( uv[1] + .44f ) * .5f );
                    bike_beam( center, mid, .009f, fracture );
                    bike_beam( mid, at( uv[0], uv[1] ), .007f, fracture );
                }
            }
            if( part.kind == role::wheel || ( !air && connected_shell && !engineering_attachment( part ) &&
                                              shell_covers( v, profile, shape, part ) ) ) {
                continue;
            }
            // Tag actual rendered roof surfaces, including surviving rails.
            // A missing roof tile never produces a solid mask.
            sink.actor_roof_occluder( part.kind == role::roof );
            const auto before = mesh.vertices.size();
            const float rise = shape.rise_at( part.mount_x );
            if( part.id == "box" && part.variant != "wheelbarrow" ) {
                // Native cargo box (zh_CN: luggage box), not a dropped item.
                // A true hollow rectangular steel basket; no top-down decal.
                const bool bike = motorcycle.has_value() || modular.pedal_cycle;
                const float x = part.mount_x - v.pivot_x + ( bike ? .10f : 0.f );
                const float z = part.mount_y - v.pivot_y;
                const float w = bike ? .44f : .76f;
                const float d = bike ? .36f : .74f;
                const float base = bike ? .74f : .32f;
                const float top = base + ( part.broken ? .18f : bike ? .32f : .43f );
                const float wall = bike ? .022f : .028f;
                const float wire = bike ? .014f : .020f;
                const float wear = part.broken ? .72f :
                                   .80f + .20f * std::clamp( part.health, 0.f, 1.f );
                const auto art = fp3d_materials::vehicle_wire_box_uv( part );
                const color3 fallback = part_paint( &part, { .30f, .32f, .33f } );
                const auto bar = [&]( float cx, float cz, float bw, float bd, float lo, float hi,
                                      const std::optional<fp3d_materials::uv_rect> &uv, float shade ) {
                    if( hi <= lo || bw <= 0.f || bd <= 0.f ) { return; }
                    const fp3d_materials::furniture_uv faces{ uv, uv, uv, uv };
                    const color3 color = shade_paint( uv ? color3{ 1.f, 1.f, 1.f } : fallback,
                                                     wear * shade );
                    sink.textured( uv.has_value() );
                    sink.color( color[0], color[1], color[2] );
                    sink.begin( fp3d_geometry::primitive::quads );
                    fp3d_geometry::box_faces( sink, cx, cz, bw, bd, lo, hi, uv, false, &faces, true );
                    sink.end();
                };
                const float lo = base + wall;
                const float hi = top - wall;
                const float ax = ( w - wall ) * .5f;
                const float az = ( d - wall ) * .5f;
                // Solid low metal tray; the open upper part exposes cargo.
                bar( x, z, w, d, base, lo, art.top, .90f );
                for( const float dx : { -ax, ax } ) {
                    for( const float dz : { -az, az } ) {
                        bar( x + dx, z + dz, wall, wall, lo, top, art.side, 1.f );
                    }
                }
                // Rims terminate against the corner posts, avoiding coplanar
                // overlapping caps at the junctions.
                for( const float dz : { -az, az } ) {
                    if( !part.broken || dz < 0.f ) {
                        bar( x, z + dz, w - 2.f * wall, wall, hi, top, art.front, 1.f );
                    }
                }
                for( const float dx : { -ax, ax } ) {
                    if( !part.broken || dx > 0.f ) {
                        bar( x + dx, z, wall, d - 2.f * wall, hi, top, art.front, 1.f );
                    }
                }
                const int nx = bike ? 3 : 5;
                const int nz = bike ? 3 : 5;
                const int rows = part.broken ? 1 : 3;
                for( int face = 0; face < 4; ++face ) {
                    const bool along_x = face < 2;
                    const float sign = face % 2 ? 1.f : -1.f;
                    const int columns = along_x ? nx : nz;
                    const float span = ( along_x ? w : d ) - 2.f * wall;
                    const float side = sign * ( along_x ? az : ax );
                    const float dy = ( hi - lo ) / ( rows + 1 );
                    for( int row = 1; row <= rows; ++row ) {
                        if( part.broken && face % 2 ) { continue; }
                        const float y = lo + dy * row;
                        bar( x + ( along_x ? 0.f : side ), z + ( along_x ? side : 0.f ),
                             along_x ? span : wire, along_x ? wire : span,
                             y - wire * .5f, y + wire * .5f, art.side, .97f );
                    }
                    for( int col = 1; col <= columns; ++col ) {
                        if( part.broken && ( col + face ) % 3 == 0 ) { continue; }
                        const float u = span * ( static_cast<float>( col ) / ( columns + 1 ) - .5f );
                        // Vertical wire segments end at horizontal wires.
                        for( int row = 0; row <= rows; ++row ) {
                            const bool rails = !part.broken || face % 2 == 0;
                            const float y0 = lo + dy * row + ( rails && row > 0 ? wire * .5f : 0.f );
                            const float y1 = lo + dy * ( row + 1 ) -
                                             ( rails && row < rows ? wire * .5f : 0.f );
                            bar( x + ( along_x ? u : side ), z + ( along_x ? side : u ),
                                 wire, wire, y0, y1, art.side, 1.f );
                        }
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( boat && !connected_shell &&
                ( part.kind == role::seat || part.id == "seat_wood" || part.id == "folding_seat" ) ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 seat = part_paint( &part, { .39f, .31f, .23f } );
                for( const float side : { -.30f, .30f } ) {
                    emit( x, z + side, .38f, .057f, .12f, .24f, shade_paint( seat, .72f ) );
                }
                emit( x, z, .50f, .83f, .23f, part.broken ? .27f : .36f, seat );
                if( !part.broken ) {
                    for( int i = 0; i < finish.ribs; ++i ) {
                        const float step = .45f / finish.ribs;
                        emit( x + .245f - step * ( i + .5f ), z, step - .012f, .78f, .36f, .38f,
                              shade_paint( seat, i % 2 == 0 ? 1.15f : .92f ) );
                    }
                    if( part.kind == role::seat ) {
                        emit( x - .215f, z, .085f, .70f, .36f, .63f, seat );
                        emit( x - .165f, z, .035f, .51f, .414f, .60f, finish.lining );
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( part.id == "directed_floodlight" && !profile.enclosed ) {
                const float x = part.mount_x - v.pivot_x, z = part.mount_y - v.pivot_y;
                const color3 steel{ .225f, .255f, .27f };
                emit( x, z, .092f, .092f, .27f, part.broken ? .55f : 1.13f, steel );
                if( !part.broken ) {
                    emit( x, z, .21f, .51f, .985f, 1.35f, steel );
                    lamp( part, x + .11f, z, .027f, .425f, 1.025f, 1.31f );
                    emit( x + .06f, z, .33f, .56f, 1.35f, 1.38f, steel );
                }
                ++counts.modular_parts;
                continue;
            }
            if( boat && part.id == "hand_paddles" ) {
                // Lash the paddle along the inside of the gunwale. It has
                // the engine flag in the simulation but no motor casing.
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y - .31f;
                const color3 ash{ .67f, .46f, .25f };
                bike_beam( {x - .42f, .33f, z}, {x + .46f, .36f, z}, .043f, ash );
                if( !part.broken ) {
                    emit( x - .34f, z, .28f, .125f, .31f, .35f, ash );
                    emit( x + .44f, z, .045f, .115f, .338f, .381f, ash );
                }
                ++counts.modular_parts;
                continue;
            }
            if( boat && !amphibious && part.kind == role::engine ) {
                // Render only an actual installed engine. The native
                // prototype has no separate propeller or rudder module.
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 casing = part_paint( &part, { .31f, .34f, .36f } );
                const color3 metal{ .42f, .45f, .47f };
                const float base = connected_shell ? .35f : .12f;
                emit( x, z, .67f, .56f, base, base + .15f, metal );
                if( !part.broken ) {
                    emit( x, z, .55f, .49f, base + .15f, base + .41f, casing );
                    emit( x, z, .49f, .43f, base + .41f, base + .47f, casing );
                    for( int i = 0; i < 4; ++i ) {
                        emit( x - .15f + i * .10f, z - .252f, .038f, .019f,
                              base + .22f, base + .34f, metal );
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( part.id == "hd_tow_cable" ) {
                // Only the installed cable's anchor/stowed loop, not a
                // fictitious connection to an unidentified second vehicle.
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 metal{ .41f, .44f, .46f };
                emit( x, z, .24f, .28f, .28f, .42f, metal );
                if( !part.broken ) {
                    for( int i = 0; i < 10; ++i ) {
                        const float a = 2.f * pi * i / 10;
                        const float b = 2.f * pi * ( i + 1 ) / 10;
                        bike_beam( {x + .18f * std::cos( a ), .46f, z + .18f * std::sin( a )},
                                   {x + .18f * std::cos( b ), .46f, z + .18f * std::sin( b )},
                                   .039f, metal );
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( part.id == "turret_mount" ) {
                // A visual mount only, independent of the installed weapon.
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const float base = air && air->wing( part.mount_x, part.mount_y ) ? .69f :
                                   cabin_roof_supports( profile, shape, part.mount_x, part.mount_y ) ?
                                   1.43f + rise : .38f;
                const color3 metal = part_paint( &part, { .31f, .34f, .32f } );
                emit( x, z, .55f, .55f, base, base + .08f, metal );
                if( !part.broken ) {
                    emit( x, z, .37f, .37f, base + .08f, base + .20f, metal );
                    emit( x, z, .24f, .43f, base + .20f, base + .28f,
                          shade_paint( metal, .73f ) );
                }
                ++counts.modular_parts;
                continue;
            }
            if( rail && !connected_shell && part.kind == role::engine ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 dark{ .14f, .18f, .195f };
                emit( x, z, .85f, .62f, .34f, .45f, dark );
                if( !part.broken ) {
                    const bool steam = part.id.find( "steam" ) != std::string::npos;
                    emit( x, z, .79f, .56f, .43f, .77f, profile.paint );
                    for( float side : { -.29f, .29f } ) {
                        for( int k = 0; k < 5; ++k ) {
                            emit( x - .24f + .12f * k, z + side, .066f, .025f, .49f, .69f, dark );
                        }
                    }
                    emit( x, z, .83f, .60f, .77f, .81f, dark );
                    if( steam ) {
                        emit( x + .23f, z, .15f, .16f, .81f, 1.13f, dark );
                        emit( x + .23f, z, .21f, .22f, 1.10f, 1.18f, { .65f, .45f, .19f } );
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( rail && !connected_shell && part.kind == role::frame ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 metal = part_paint( &part, { .36f, .38f, .40f } );
                emit( x, z, .98f, .18f, .25f, .39f, metal );
                emit( x, z, .18f, .98f, .25f, .39f, metal );
                if( !part.broken && ( part.mount_y == shape.z_min || part.mount_y == shape.z_max ) ) {
                    const float side = part.mount_y == shape.z_min ? -.41f : .41f;
                    emit( x, z + side, 1.f, .085f, .22f, .36f, profile.paint );
                    emit( x, z + side, 1.f, .13f, .36f, .39f, shade_paint( metal, 1.18f ) );
                }
                if( !part.broken && part.id == "xlframe" ) {
                    emit( x, z, .96f, .96f, .39f, .45f, shade_paint( metal, .85f ) );
                }
                ++counts.modular_parts;
                continue;
            }
            if( rail && part.id == "spring_plate" ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 metal{ .24f, .26f, .28f };
                emit( x, z, .68f, .22f, .24f, .31f, metal );
                if( !part.broken ) {
                    emit( x, z, .49f, .18f, .20f, .24f, metal );
                    emit( x, z, .28f, .15f, .16f, .20f, metal );
                }
                ++counts.modular_parts;
                continue;
            }
            const float work_phase = attachment_phase( v, part, animation_ms );
            if( emit_engineering_part( v, part, emit, bike_beam, quad, work_phase ) ) {
                counts.modular_parts += mesh.vertices.size() != before;
                continue;
            }
            if( forklift && !connected_shell && part.kind == role::roof ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 paint = part_paint( &part, { .42f, .43f, .44f } );
                if( !part.broken ) {
                    emit( x, z, .96f, .92f, 1.48f, 1.55f, paint );
                }
                sink.actor_roof_occluder( false );
                for( float dx : { -.41f, .41f } ) {
                    for( float dz : { -.40f, .40f } ) {
                        bike_beam( {x + dx, .32f, z + dz},
                                   {x + dx, part.broken ? .78f : 1.48f, z + dz}, .075f, paint );
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( emit_farm_part( v, part, tractor, wagon, connected_shell, emit, bike_beam,
                                work_phase ) ) {
                counts.modular_parts += mesh.vertices.size() != before;
                continue;
            }
            if( rise > 0.f && part.mount_x <= shape.roof_x_max &&
                emit_tall_cabin_part( v, part, rise, profile.paint, emit ) ) {
                ++counts.modular_parts;
                continue;
            }
            if( ( compact_cart && emit_compact_cart_part( v, part, bike_beam, emit, quad ) ) ||
                ( utility_cart && emit_open_utility_cart_part( v, part, bike_beam, emit ) ) ) {
                counts.modular_parts += mesh.vertices.size() != before;
                continue;
            }
            // Native K9/animal modules must remain visible inside a closed
            // cabin. Keep the enclosure hollow and represent a damaged cage
            // with its tray only; never create cages from the vehicle name.
            if( profile.enclosed && !utility_cart && part.id == "animal_compartment" ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 steel{ .34f, .36f, .38f };
                const color3 tray = part_paint( &part, color3{ .22f, .23f, .24f } );
                emit( x, z, .86f, .80f, .35f, .42f, tray );
                if( !part.broken ) {
                    for( float dx : { -.40f, .40f } ) {
                        for( float dz : { -.37f, .37f } ) {
                            emit( x + dx, z + dz, .043f, .043f, .42f, 1.05f, steel );
                        }
                        for( int i = -2; i <= 2; ++i ) {
                            emit( x + dx, z + i * .12f, .028f, .028f, .42f, 1.04f, steel );
                        }
                        emit( x + dx, z, .043f, .78f, 1.02f, 1.07f, steel );
                    }
                    for( float dz : { -.37f, .37f } ) {
                        for( int i = -2; i <= 2; ++i ) {
                            emit( x + i * .14f, z + dz, .028f, .028f, .42f, 1.04f, steel );
                        }
                        emit( x, z + dz, .84f, .043f, 1.02f, 1.07f, steel );
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( !utility_cart && !motorcycle && !modular.pedal_cycle && part.kind == role::seat ) {
                emit_cabin_seat( v, part, finish, emit );
                ++counts.modular_parts;
                continue;
            }
            if( profile.enclosed && part.id == "muffler" && !aircraft && !boat && !rail ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 exhaust{ .34f, .36f, .38f };
                emit( x, z, .54f, .29f, .08f, .24f, exhaust );
                if( !part.broken ) {
                    const float tip = std::max( shape.x_min - v.pivot_x - .52f, x - 1.10f );
                    bike_beam( {x - .25f, .14f, z}, {tip, .14f, z}, .07f, exhaust );
                    emit( tip, z, .025f, .075f, .105f, .175f, { .075f, .08f, .085f } );
                }
                ++counts.modular_parts;
                continue;
            }
            if( profile.enclosed && part.id.find( "seatbelt" ) == 0 ) {
                const auto seat = std::find_if( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
                    return p.kind == role::seat && p.mount_x == part.mount_x &&
                           p.mount_y == part.mount_y && !p.broken;
                } );
                if( seat != v.parts.end() && !part.broken ) {
                    const float x = part.mount_x - v.pivot_x;
                    const float z = part.mount_y - v.pivot_y;
                    const color3 webbing{ .105f, .115f, .125f };
                    // Stow belt beside the backrest, not across the empty seat.
                    bike_beam( {x - .19f, .965f, z + .30f},
                               {x + .12f, .57f, z + .30f}, .032f, webbing );
                    emit( x + .11f, z - .30f, .07f, .035f, .51f, .64f, webbing );
                    emit( x + .11f, z - .30f, .045f, .039f, .616f, .640f,
                          { .54f, .09f, .07f } );
                    ++counts.modular_parts;
                }
                continue;
            }
            if( profile.enclosed && part.id == "inboard_mirror" ) {
                const float x = part.mount_x - v.pivot_x + .12f;
                const float z = part.mount_y - v.pivot_y;
                const float y = 1.15f + rise;
                emit( x, z, .05f, .05f, y, y + .16f, { .17f, .18f, .19f } );
                if( !part.broken ) {
                    emit( x - .06f, z, .09f, .30f, y - .06f, y + .055f,
                          { .17f, .18f, .19f } );
                    emit( x - .112f, z, .012f, .27f, y - .045f, y + .04f,
                          { .48f, .54f, .59f } );
                }
                ++counts.modular_parts;
                continue;
            }
            if( profile.enclosed && part.kind == role::other && part.id.find( "dashboard" ) != std::string::npos ) {
                const float x = part.mount_x - v.pivot_x + .67f;
                const float z = part.mount_y - v.pivot_y;
                emit( x, z, .34f, .75f, .77f, .89f, { .16f, .16f, .18f } );
                if( !part.broken ) {
                    cabin::emit_console( x, z, finish, aircraft, emit );
                    // Speed uses the real native velocity (hundredths of mph).
                    const color3 bezel{ .085f, .09f, .105f };
                    const color3 dial{ .36f, .40f, .42f };
                    emit( x - .185f, z, .035f, .48f, .825f, .96f, bezel );
                    for( float side : { -.12f, .12f } ) {
                        emit( x - .208f, z + side, .018f, .14f, .845f, .935f, dial );
                        for( int i = -2; i <= 2; ++i ) {
                            const float mark = i * .92f;
                            const float y = .889f + .033f * std::cos( mark );
                            emit( x - .219f, z + side + .056f * std::sin( mark ),
                                  .009f, .007f, y, y + .009f, finish.metal );
                        }
                        if( side < 0.f ) {
                            const float speed = std::clamp( std::abs( static_cast<float>( v.velocity_vmi ) ) /
                                                           12000.f, 0.f, 1.f );
                            const float angle = ( -130.f + 260.f * speed ) * pi / 180.f;
                            bike_beam( { x - .224f, .89f, z + side },
                                       { x - .224f, .89f + .035f * std::cos( angle ),
                                         z + side + .052f * std::sin( angle ) }, .009f, { .90f, .31f, .18f } );
                        } else {
                            emit( x - .220f, z + side, .012f, .018f, .85f, .916f, bezel );
                        }
                    }
                    for( float side : { -.295f, .295f } ) {
                        if( aircraft ) {
                            continue;
                        }
                        emit( x - .18f, z + side, .025f, .10f, .81f, .875f, bezel );
                        for( int i = 0; i < 3; ++i ) {
                            emit( x - .196f, z + side, .013f, .09f, .817f + i * .018f,
                                  .823f + i * .018f, dial );
                        }
                    }
                }
                ++counts.modular_parts;
                continue;
            }
            if( motorcycle && emit_motorcycle_part( v, part, bike_beam, emit, lamp, *motorcycle,
                    trike.has_value(), scooter, inline_fork ) ) {
                counts.modular_parts += mesh.vertices.size() != before;
                continue;
            }
            if( part.kind == role::light ) {
                const bool rear = part.id.find( "tail" ) != std::string::npos ||
                                  part.id.find( "brake" ) != std::string::npos;
                const bool has_roof = cabin_roof_supports( profile, shape, part.mount_x, part.mount_y );
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                if( part.id == "light_red" || part.id == "light_blue" ) {
                    // The ambulance also mounts its warning lights on the
                    // transverse board immediately ahead of the cargo roof.
                    // Never put a lightbar on a deleted roof or invent a lamp.
                    float base = .59f;
                    float cx = x;
                    if( has_roof ) {
                        base = 1.42f + rise;
                    } else if( connected_shell ) {
                        const auto cell = profile.cells.find( {part.mount_x, part.mount_y} );
                        if( cell != profile.cells.end() && cell->second.body &&
                            !cell->second.body_broken &&
                            cabin_roof_supports( profile, shape, part.mount_x - 1, part.mount_y ) ) {
                            base = 1.42f + shape.rise_at( part.mount_x - 1 );
                            cx -= .43f;
                        }
                    }
                    const color3 housing{ .16f, .17f, .18f };
                    emit( cx, z, .24f, .58f, base, base + .045f, housing );
                    lamp( part, cx, z, .21f, .54f, base + .045f, base + .145f );
                } else if( part.id == "aisle_lights" ) {
                    if( has_roof ) {
                        const float ceiling = air ? ( air->joint( part.mount_x )[4][0].y +
                                              air->joint( part.mount_x + 1 )[4][0].y ) * .5f : 1.37f + rise;
                        emit( x, z, .44f, .18f, ceiling - .06f, ceiling, finish.lining );
                        lamp( part, x, z, .37f, .13f, ceiling - .074f, ceiling - .057f );
                    }
                } else {
                    const float height = has_roof ? 1.43f + rise : .59f;
                    lamp( part, x + ( rear ? -.41f : .41f ), z, .14f, .23f, height, height + .14f );
                }
                ++counts.modular_parts;
                continue;
            }
            if( rolling_trash_can && part.id == "xlframe" ) {
                continue;
            }
            if( rolling_trash_can && part.id == "integrated_trashcan" ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const auto art = fp3d_materials::rolling_trash_can_uv();
                const auto box = [&]( float cx, float cz, float w, float d, float bottom, float top,
                                      const auto &uv, color3 fallback ) {
                    const fp3d_materials::furniture_uv faces{ uv, uv, uv, uv };
                    const auto color = uv ? color3{ 1.f, 1.f, 1.f } : fallback;
                    sink.textured( uv.has_value() );
                    sink.color( color[0], color[1], color[2] );
                    sink.begin( fp3d_geometry::primitive::quads );
                    fp3d_geometry::box_faces( sink, cx, cz, w, d, bottom, top, uv, false, &faces, true );
                    sink.end();
                };
                const color3 coating = part_paint( &part, fp3d_materials::rolling_trash_can_color()
                                                  .value_or( color3{ .26f, .27f, .26f } ) );
                const color3 charcoal{ .15f, .15f, .15f };
                box( x, z, .56f, .56f, rolling_bin::body_bottom, .95f, art.side, coating );
                box( x, z, rolling_bin::lid_width, rolling_bin::lid_width, .95f, rolling_bin::lid_top,
                     art.top, charcoal );
                for( const float side : { -.16f, .16f } ) {
                    box( x - .30f, z + side, .09f, .05f, .88f, .93f, art.top, charcoal );
                }
                box( x - .35f, z, .045f, .36f, .88f, .93f, art.top, charcoal );
                ++counts.modular_parts;
                continue;
            }
            if( !connected_shell && modular.pedal_cycle &&
                emit_bicycle_part( v, part, bike_wheel, bike_beam, emit ) ) {
                counts.modular_parts += mesh.vertices.size() != before;
                continue;
            }
            if( ( aircraft || rail ) &&
                ( is_steering_wheel( part ) || part.id == "controls_electronic" ) ) {
                cabin::emit_controls( part.mount_x - v.pivot_x, part.mount_y - v.pivot_y,
                                      aircraft, part.broken, finish, emit, bike_beam );
                ++counts.modular_parts;
                continue;
            }
            if( !motorcycle && !modular.pedal_cycle && is_steering_wheel( part ) ) {
                emit_steering_wheel( sink, quad, v, part,
                                     profile.enclosed ? enclosed_cab_vertical_scale : 1.f,
                                     !aircraft && !boat && !rail ? motion.steering : 0.f );
                const bool seated = std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
                    return p.kind == role::seat && p.mount_x == part.mount_x &&
                           p.mount_y == part.mount_y && !p.broken;
                } );
                if( profile.enclosed && seated && !part.broken && !aircraft && !boat && !rail ) {
                    const float x = part.mount_x - v.pivot_x;
                    const float z = part.mount_y - v.pivot_y;
                    const color3 pedal{ .13f, .145f, .16f };
                    for( float side : { -.13f, .13f } ) {
                        bike_beam( {x + .42f, .38f, z + side},
                                   {x + .53f, .51f, z + side}, .035f, pedal );
                        emit( x + .42f, z + side, .13f, .10f, .365f, .40f, pedal );
                    }
                    // The selector is a cosmetic of controls, not an item.
                    const float side = panel_at( v, part ).outward < 0.f ? .30f : -.30f;
                    emit( x + .12f, z + side, .16f, .12f, .35f, .50f, pedal );
                    bike_beam( {x + .12f, .50f, z + side},
                               {x + .05f, .71f, z + side}, .035f, pedal );
                    emit( x + .05f, z + side, .085f, .07f, .70f, .755f, pedal );
                }
                ++counts.modular_parts;
                continue;
            }
            const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::vehicle_key( part ) );
            const bool cabin_equipment = part.kind == role::cargo || part.kind == role::engine ||
                                         part.kind == role::other ||
                                         part.id.find( "solar_panel" ) != std::string::npos;
            const auto &body = cabin_equipment && connected_shell && shape.rows.count( part.mount_x ) ?
                               profile : modular;
            if( !emit_modular_part( v, part, body, uv, emit, rise ) ) {
                const bool tall_lateral = part.kind == role::window && lateral_windshield( shape, part );
                const bool side_window = part.kind == role::window && !tall_lateral &&
                                         part.id.find( "windshield" ) == std::string::npos;
                if( part.kind == role::window && !side_window ) {
                    const bool front = standalone_windshield( shape, part );
                    const auto run = front ? standalone_run( v, profile, shape, part ) :
                                     std::optional<glass_quad>( modular_glass_quad( v, part, rise, tall_lateral ) );
                    if( !run ) {
                        continue;
                    }
                    const auto &pane = *run;
                    if( boat && !amphibious && front ) {
                        const color3 seal{ .15f, .21f, .23f };
                        for( int i : { 0, 1 } ) {
                            const auto &p = pane[i];
                            bike_beam( { p.x - .20f, connected_shell ? .35f : .12f, p.z }, p, .065f, seal );
                            if( connected_shell ) {
                                const auto &top = pane[3 - i];
                                bike_beam( top, { top.x, 1.42f + rise, top.z }, .065f, seal );
                            }
                        }
                        emit( pane[0].x - .065f, ( pane[0].z + pane[1].z ) * .5f, .17f,
                              pane[1].z - pane[0].z, .79f, .89f, seal );
                    }
                    const color3 trim{ .26f, .29f, .31f };
                    for( std::size_t i = 0; i < pane.size(); ++i ) {
                        if( !part.broken || i == 0 ) {
                            cabin_frame_beam( quad, pane[i], pane[( i + 1 ) % pane.size()], .065f, trim );
                        }
                    }
                }
                if( part.kind == role::door || part.kind == role::armor || side_window ) {
                    const float damage = part.broken ? .57f : .55f + .45f * std::clamp( part.health, 0.f, 1.f );
                    const panel_transform panel( v, part, rise > 0.f );
                    if( part.kind == role::door ) {
                        auto leaf = part;
                        leaf.glazed_door |= moving_door_glass( profile, shape, part );
                        emit_door( leaf, part_paint( &part, shade_paint( profile.paint, damage ) ),
                                   { .47f * damage, .50f * damage, .53f * damage },
                                   panel.panel, emit, rise );
                    } else if( side_window ) {
                        emit_side_window( { .34f * damage, .45f * damage, .50f * damage }, emit );
                    } else {
                        const auto sticker = [&]( const auto &art, float width, float bottom, float top ) {
                            emit_door_sticker( sink, art, width, bottom, top );
                        };
                        const auto &cell = profile.cells.at( {part.mount_x, part.mount_y} );
                        const auto metal = part_paint( &part,
                                           { .47f * damage, .50f * damage, .53f * damage } );
                        if( cell.window_art && standalone_windshield( shape, *cell.window_art ) ) {
                            // On an open chassis, terminate add-on armor at the sill.
                            emit( 0, 0, part.broken ? .35f : .88f, .13f, .30f,
                                  part.broken ? .55f : .85f, metal );
                        } else {
                            emit_armor( part, metal, uv, emit, sticker );
                        }
                    }
                    for( size_t i = before; i < mesh.vertices.size(); ++i ) {
                        auto &vertex = mesh.vertices[i];
                        const auto [x, y, z] = vertex.position;
                        const auto [nx, ny, nz] = vertex.normal;
                        const point3 p = panel.position( { x, y, z } );
                        const point3 n = panel.direction( { nx, ny, nz } );
                        vertex.position = { p.x, p.y, p.z };
                        vertex.normal = { n.x, n.y, n.z };
                    }
                }
            }
            counts.modular_parts += mesh.vertices.size() != before;
        }
        sink.actor_roof_occluder( false );
        const auto first_wheel_vertex = mesh.vertices.size();
        const auto cart_wheel = [&]( float x, float z, bool broken, float scale ) {
            const auto first = mesh.vertices.size();
            fp3d_geometry::vehicle_wheel( sink, x, z, broken, true,
                                          std::optional<fp3d_materials::uv_rect>{}, scale );
            const float phase = wheel_phase( .34f * scale, broken );
            const float cy = .352f * scale;
            if( phase != 0.f ) {
                const float cs = std::cos( phase ), ss = std::sin( phase );
                for( size_t i = first; i < mesh.vertices.size(); ++i ) {
                    auto &vertex = mesh.vertices[i];
                    const float dx = vertex.position[0] - x, dy = vertex.position[1] - cy;
                    const float nx = vertex.normal[0], ny = vertex.normal[1];
                    vertex.position[0] = x + cs * dx - ss * dy;
                    vertex.position[1] = cy + ss * dx + cs * dy;
                    vertex.normal[0] = cs * nx - ss * ny;
                    vertex.normal[1] = ss * nx + cs * ny;
                }
            }
        };
        for( const auto &part : v.parts ) {
            if( part.kind != role::wheel ) {
                continue;
            }
            if( rolling_trash_can && part.id == "wheel_caster_large" ) {
                for( const float side : { -rolling_bin::wheel_z, rolling_bin::wheel_z } ) {
                    cart_wheel( part.mount_x - v.pivot_x + rolling_bin::wheel_x,
                                part.mount_y - v.pivot_y + side, part.broken, rolling_bin::wheel_scale );
                }
                counts.wheels += 2;
                continue;
            }
            if( compact_cart ) {
                const unsigned wheels = emit_compact_cart_wheels( v, part, cart_wheel, bike_wheel,
                                        bike_beam );
                if( wheels ) {
                    counts.wheels += wheels;
                    continue;
                }
            }
            if( utility_cart && part.id == "wheel_small" ) {
                const bool left = std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
                    return p.mount_y > part.mount_y;
                } );
                cart_wheel( part.mount_x - v.pivot_x, part.mount_y - v.pivot_y +
                            ( left ? -.43f : .43f ), part.broken, .68f );
                ++counts.wheels;
                continue;
            }
            if( profile.pedal_cycle && !profile.enclosed &&
                emit_bicycle_part( v, part, bike_wheel, bike_beam, emit ) ) {
                counts.wheels += part.id == "wheel_tricycle" ? 3 : 1;
                continue;
            }
            if( rail_wheel_part( part ) ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const color3 metal = part_paint( &part, { .43f, .46f, .49f } );
                if( part.id == "rail_wheel_small_pair" ) {
                    for( float side : { -.27f, .27f } ) {
                        emit_rail_wheel( x, z + side, .22f, side < 0.f ? 1.f : -1.f,
                                         part.broken, metal, emit, quad, wheel_phase( .22f, part.broken ) );
                    }
                    if( !part.broken ) {
                        emit( x, z, .10f, .54f, .20f, .27f, metal );
                    }
                } else {
                    // Rail wheels keep their exact native lateral mount.
                    // Do not push them out toward automobile wheel arches.
                    const float middle = ( shape.z_min + shape.z_max ) * .5f;
                    const float flange = part.mount_y < middle ? 1.f : -1.f;
                    emit_rail_wheel( x, z, .40f, flange, part.broken, metal, emit, quad,
                                     wheel_phase( .40f, part.broken ) );
                    const auto mate = std::find_if( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
                        return rail_wheel_part( p ) && p.id != "rail_wheel_small_pair" &&
                               !p.broken && p.mount_x == part.mount_x && p.mount_y > part.mount_y;
                    } );
                    if( !part.broken && mate != v.parts.end() ) {
                        const int span = mate->mount_y - part.mount_y;
                        if( span <= 5 ) {
                            emit( x, z + span * .5f, .13f, static_cast<float>( span ),
                                  .34f, .45f, shade_paint( metal, .65f ) );
                            // A compact bolster between the two installed
                            // rail wheels. It follows the axle, never a
                            // disconnected or missing wheel.
                            const color3 bolster{ .205f, .225f, .245f };
                            emit( x, z + span * .5f, .43f,
                                  std::max( .18f, span - .28f ), .46f, .57f, bolster );
                            for( float dz : { .13f, span - .13f } ) {
                                emit( x, z + dz, .31f, .19f, .32f, .54f, bolster );
                            }
                        }
                    }
                }
                // Count installed native parts (one paired-wheel part is one).
                ++counts.wheels;
                continue;
            }
            if( part.id == "roller_drum" ) {
                const float x = part.mount_x - v.pivot_x;
                const float z = part.mount_y - v.pivot_y;
                const float radius = part.broken ? .32f : .49f;
                // Adjacent intact native drums meet across their shared
                // axle. A missing or destroyed segment is not bridged.
                const auto neighbor = [&]( int dz ) {
                    return std::any_of( v.parts.begin(), v.parts.end(), [&]( const part_view &p ) {
                        return p.id == "roller_drum" && !p.broken &&
                               p.mount_x == part.mount_x && p.mount_y == part.mount_y + dz;
                    } );
                };
                const bool contiguous = !part.broken && neighbor( -1 ) && neighbor( 1 );
                emit_engineering_drum( x, z, radius + .012f, radius,
                                       part.broken ? .68f : 1.f,
                                       part_paint( &part, { .40f, .42f, .43f } ), !contiguous, quad,
                                       wheel_phase( radius, part.broken ) );
                ++counts.wheels;
                continue;
            }
            const auto spec = wheel_placement( v, part, profile );
            if( part.id == "wheel_wood" || part.id == "wheel_wood_b" ) {
                emit_wooden_wheel( part.mount_x - v.pivot_x,
                                   part.mount_y - v.pivot_y + spec.lateral_offset,
                                   part.id == "wheel_wood_b" ? .58f : .43f, part.broken,
                                   part_paint( &part, { .48f, .33f, .19f } ), emit, bike_beam,
                                   wheel_phase( part.id == "wheel_wood_b" ? .58f : .43f, part.broken ) );
                ++counts.wheels;
                continue;
            }
            const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::vehicle_key( part ) );
            const float lateral = motorcycle ? sidecar_wheel_offset( v, part, *motorcycle ) :
                                  spec.lateral_offset;
            const bool tractor_front = tractor && std::any_of( v.parts.begin(), v.parts.end(),
            [&]( const part_view &p ) {
                return p.mount_x == part.mount_x && p.mount_y == part.mount_y &&
                       p.id.find( "wheel_mount" ) == 0 && p.id.find( "steerable" ) != std::string::npos;
            } );
            const float wheel_scale = tractor && part.id == "wheel_wide_or" ?
                                      ( tractor_front ? 1.12f : 1.54f ) :
                                      scooter && part.id == "wheel_small" ? .78f :
                                      motorcycle && part.id == "wheel_motorbike_or" ? 1.08f :
                                      part.id == "wheel_armor" ? 1.18f :
                                      part.id == "wheel_wide" ? 1.14f : 1.f;
            const bool road_detail = !spec.narrow && !trike && !scooter && !motorcycle &&
                                     !boat && !aircraft && !rail && !compact_cart && !utility_cart;
            const float wx = part.mount_x - v.pivot_x;
            const float wz = part.mount_y - v.pivot_y + lateral;
            const bool narrow_wheel = spec.narrow || trike.has_value() || scooter;
            const size_t wheel_start = mesh.vertices.size();
            fp3d_geometry::vehicle_wheel( sink, wx, wz, part.broken,
                                          narrow_wheel, uv, wheel_scale, road_detail );
            if( !part.broken && ( motion.distance != 0.0 || motion.steering != 0.f ) ) {
                const bool steerable = motion.steering != 0.f && std::any_of( v.parts.begin(), v.parts.end(),
                [&]( const part_view &p ) {
                    return p.mount_x == part.mount_x && p.mount_y == part.mount_y && !p.broken &&
                           p.id.find( "wheel_mount" ) == 0 &&
                           p.id.find( "steerable" ) != std::string::npos;
                } );
                const float steer = steerable ? motion.steering * pi / 180.f : 0.f;
                const float radius = ( narrow_wheel ? .34f : .45f ) * wheel_scale;
                const float wy = radius + .012f * wheel_scale;
                const float spin = static_cast<float>( std::fmod( -motion.distance / radius, 2.0 * pi ) );
                if( spin != 0.f || steer != 0.f ) {
                    const float cs = std::cos( spin ), ss = std::sin( spin );
                    const float ct = std::cos( steer ), st = std::sin( steer );
                    const auto rotate = [&]( float x, float y, float z ) {
                        const float rx = cs * x - ss * y;
                        const float ry = ss * x + cs * y;
                        return std::array<float, 3>{ ct * rx - st * z, ry, st * rx + ct * z };
                    };
                    for( size_t i = wheel_start; i < mesh.vertices.size(); ++i ) {
                        auto &vertex = mesh.vertices[i];
                        const auto p = rotate( vertex.position[0] - wx, vertex.position[1] - wy,
                                               vertex.position[2] - wz );
                        vertex.position = { wx + p[0], wy + p[1], wz + p[2] };
                        vertex.normal = rotate( vertex.normal[0], vertex.normal[1], vertex.normal[2] );
                    }
                }
            }
            if( road_detail && !part.broken ) {
                const auto cell = profile.cells.find( {part.mount_x, part.mount_y} );
                if( cell != profile.cells.end() && cell->second.frame && !cell->second.broken_frame ) {
                    // Short hub-to-frame arm at the actual installed wheel.
                    // Do not span vacant tiles or synthesize a missing axle.
                    const float hub_y = .462f * wheel_scale;
                    const float mount_z = part.mount_y - v.pivot_y;
                    const color3 steel{ .26f, .28f, .30f };
                    if( std::abs( wz - mount_z ) > .08f ) {
                        bike_beam( {wx, hub_y, wz}, {wx, .30f, mount_z}, .085f, steel );
                    }
                    emit( wx, mount_z, .13f, .13f, .22f, .34f, steel );
                }
            }
            ++counts.wheels;
        }
        const vehicle_transform transform( v, scene, profile, visual );
        const bool measure = can_cache_body && !reuse_bounds && first < mesh.vertices.size() &&
                             camera_visibility->entries.size() < max_cached_bodies;
        const float bound = std::numeric_limits<float>::infinity();
        gpu_body_bounds bounds{ { bound, bound, bound }, { -bound, -bound, -bound } };
        for( size_t i = first; i < mesh.vertices.size(); ++i ) {
            auto &vertex = mesh.vertices[i];
            const auto [x, y, z] = vertex.position;
            const float scale = i < first_wheel_vertex ? transform.scale : 1.f;
            const point3 p = transform.position( { x, y, z }, scale );
            vertex.position = { p.x, p.y, p.z };
            if( measure ) {
                for( size_t axis = 0; axis < vertex.position.size(); ++axis ) {
                    bounds.min[axis] = std::min( bounds.min[axis], vertex.position[axis] );
                    bounds.max[axis] = std::max( bounds.max[axis], vertex.position[axis] );
                }
            }
            const auto [nx, ny, nz] = vertex.normal;
            const float sy = ny / scale;
            const float length = std::hypot( nx, sy, nz );
            if( length > 0.f ) {
                vertex.normal = transform.grade.rotate( ( transform.cosine * nx - transform.sine * nz ) / length,
                                sy / length, ( transform.sine * nx + transform.cosine * nz ) / length );
            }
        }
        if( measure && std::isfinite( bounds.min[0] ) && std::isfinite( bounds.min[1] ) &&
            std::isfinite( bounds.min[2] ) && std::isfinite( bounds.max[0] ) &&
            std::isfinite( bounds.max[1] ) && std::isfinite( bounds.max[2] ) ) {
            for( size_t axis = 0; axis < bounds.min.size(); ++axis ) {
                bounds.min[axis] -= .04f;
                bounds.max[axis] += .04f;
            }
            camera_visibility->entries.emplace( v.render_identity, gpu_body_visibility::entry{
                v, scene.origin, bounds, fp3d_materials::revision(), motion.distance, motion.steering,
                motion.rotor, camera_visibility->frame
            } );
        }
        if( groups && !per_vehicle.empty() ) {
            const bool rail = std::any_of( v.parts.begin(), v.parts.end(), []( const part_view &part ) {
                return part.kind == role::wheel && part.id.find( "rail_wheel" ) != std::string::npos;
            } );
            groups->push_back( { ranges.size(), v.origin, rail } );
            ranges.insert( ranges.end(), per_vehicle.begin(), per_vehicle.end() );
            per_vehicle.clear();
        }
    }
    return counts;
}

unsigned append_gpu_vehicle_glass( const fp3d_snapshot::scene_snapshot &scene,
                                   const fp3d_camera::frustum &view, fp3d_camera::offset camera,
                                   fp3d_geometry::mesh &mesh,
                                   std::vector<fp3d_geometry::draw_range> &ranges,
                                   const std::array<float, 4> *clear_tint,
                                   std::vector<gpu_vehicle_draw_group> *groups,
                                   std::uint64_t animation_ms,
                                   const fp3d_camera::offset *rider_visual )
{
    unsigned count = 0;
    std::vector<fp3d_geometry::draw_range> per_vehicle;
    for( const auto *native : visible_glass_vehicles( scene, view, camera ) ) {
        const auto animated = animated_doors( *native, animation_ms );
        const auto *v = animated ? &*animated : native;
        fp3d_geometry::primitive_mesh_sink sink( mesh, groups ? per_vehicle : ranges );
        const auto profile = build_shell( *v );
        const auto shape = build_silhouette( *v, profile );
        const vehicle_transform transform( *v, scene, profile, vehicle_visual_pose( *v, scene, animation_ms, rider_visual ) );
        const auto append = [&]( glass_quad quad, const std::array<float, 4> &tint,
                                 const std::optional<fp3d_materials::uv_rect> &art = std::nullopt ) {
            for( auto &point : quad ) {
                point = transform.position( point, transform.scale );
            }
            emit_glass_quad( sink, quad, clear_tint ? *clear_tint : tint, art );
            ++count;
        };
        std::optional<aircraft::airframe> air;
        if( shape.aircraft ) {
            air.emplace( *v, profile );
            const auto skip = []( const auto &... ) {};
            aircraft::emit_shell<true>( *air, skip, skip, [&]( const glass_quad &pane ) {
                append( pane, { .20f, .38f, .48f, .40f } );
            }, skip );
        } else if( shape.usable ) {
            const auto eye = transform.local_eye( camera );
            for( const auto &pane : closed_glass_panes( *v, profile, shape, eye ) ) {
                append( pane, { .29f, .46f, .56f, .32f } );
            }
        }
        for( const auto &part : v->parts ) {
            if( ( !has_glazing( part ) && !moving_door_glass( profile, shape, part ) ) ||
                ( part.kind == role::window && native_door_open( profile, part.mount_x, part.mount_y ) ) ) {
                continue;
            }
            if( air && air->covers( part ) ) {
                continue;
            }
            if( !air && !part.open && shape.usable && ( end_glass( *v, profile, shape, part ) ||
                ( shape.rows.count( part.mount_x ) &&
                  has_visual_side_glass( profile, shape, part.mount_x, part.mount_y ) &&
                  ( part.mount_y == shape.rows.at( part.mount_x ).first ||
                    part.mount_y == shape.rows.at( part.mount_x ).second ) ) ) ) {
                continue;
            }
            if( standalone_windshield( shape, part ) ) {
                if( const auto run = standalone_run( *v, profile, shape, part ) ) {
                    append( *run, modular_glass_tint( false ) );
                }
                continue;
            }
            const auto art = clear_tint ? std::nullopt :
                             fp3d_materials::lookup_gpu( fp3d_materials::vehicle_key( part ) );
            append( modular_glass_quad( *v, part, shape.rise_at( part.mount_x ), lateral_windshield( shape, part ) ),
                    modular_glass_tint( art.has_value() ), art );
        }
        if( groups && !per_vehicle.empty() ) {
            groups->push_back( { ranges.size(), v->origin } );
            ranges.insert( ranges.end(), per_vehicle.begin(), per_vehicle.end() );
            per_vehicle.clear();
        }
    }
    return count;
}

std::uint64_t topology_signature( const vehicle_view &v )
{
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    blend_hash( hash, std::hash<int>{}( v.pivot_x ) );
    blend_hash( hash, std::hash<int>{}( v.pivot_y ) );
    for( const part_view &p : v.parts ) {
        blend_hash( hash, std::hash<int>{}( p.index ) );
        blend_hash( hash, std::hash<int>{}( p.mount_x ) );
        blend_hash( hash, std::hash<int>{}( p.mount_y ) );
        blend_hash( hash, std::hash<std::string>{}( p.id ) );
        blend_hash( hash, std::hash<std::string>{}( p.variant ) );
        blend_hash( hash, std::hash<std::string>{}( p.looks_like ) );
        blend_hash( hash, std::hash<unsigned>{}( static_cast<unsigned>( p.kind ) ) );
        blend_hash( hash, p.broken );
        blend_hash( hash, p.open );
        blend_hash( hash, p.glazed_door );
        blend_hash( hash, std::hash<float>{}( p.health ) );
    }
    return hash;
}


} // namespace fp3d_vehicle
#endif
