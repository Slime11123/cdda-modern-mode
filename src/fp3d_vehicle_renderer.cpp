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
#include "fp3d_snapshot.h"

namespace fp3d_vehicle
{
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
    const part_view *roof_art = nullptr;
};

struct shell_profile {
    using key = std::pair<int, int>;
    std::map<key, shell_cell> cells;
    bool enclosed = false;
    bool pedal_cycle = false;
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
            default:
                break;
        }
        const int priority = part.broken ? 0 :
                             part.kind == role::roof ? 5 :
                             part.kind == role::body ?
                             ( part.id.find( "board" ) != std::string::npos ? 4 : 2 ) :
                             part.kind == role::door ? 3 : -1;
        if( priority > paint_priority &&
            fp3d_materials::vehicle_body_color( fp3d_materials::vehicle_key( part ) ) ) {
            paint_source = &part;
            paint_priority = priority;
        }
    }
    if( paint_source ) {
        profile.paint = *fp3d_materials::vehicle_body_color(
                            fp3d_materials::vehicle_key( *paint_source ) );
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
using color3 = std::array<float, 3>;

struct vehicle_transform {
    tripoint_rel_ms offset;
    float cosine;
    float sine;
    float scale;

    vehicle_transform( const vehicle_view &v, const fp3d_snapshot::scene_snapshot &scene,
                       const shell_profile &profile ) :
        offset( v.origin - scene.origin ), cosine( std::cos( v.angle_degrees * pi / 180.f ) ),
        sine( std::sin( v.angle_degrees * pi / 180.f ) ),
        scale( profile.enclosed ? enclosed_cab_vertical_scale : 1.f ) {}

    point3 position( const point3 &p, float vertical_scale ) const {
        return { offset.x() + cosine * p.x - sine * p.z,
                 offset.z() * fp3d_camera::floor_height + p.y * vertical_scale,
                 offset.y() + sine * p.x + cosine * p.z };
    }
    point3 local_eye( fp3d_camera::offset camera ) const {
        const float x = camera.x - offset.x();
        const float z = camera.y - offset.y();
        return { cosine * x + sine * z,
                 ( camera.height - offset.z() * fp3d_camera::floor_height ) / scale,
                 -sine * x + cosine * z };
    }
};

struct panel_transform {
    panel_pose panel;
    float tx;
    float tz;
    float sine;
    float cosine;

    panel_transform( const vehicle_view &v, const part_view &part, bool tall = false ) :
        panel( panel_at( v, part ) ) {
        const float depth = part.kind == role::door ? .48f : part.kind == role::armor ? .49f : .34f;
        tx = part.mount_x - v.pivot_x + panel.nx * depth;
        tz = part.mount_y - v.pivot_y + panel.nz * depth;
        const bool sliding = tall && part.open && part.id == "door_sliding";
        if( sliding ) {
            tx += panel.along_x ? -.82f : panel.nx * .08f;
            tz += panel.along_x ? panel.nz * .08f : -.82f;
        }
        const bool hinged = part.kind == role::door && part.open &&
                            !( tall && ( sliding || part.id == "door_shutter" ) );
        const float angle = hinged ? -panel.outward * 77.f * pi / 180.f : 0.f;
        sine = std::sin( angle );
        cosine = std::cos( angle );
    }

    point3 direction( const point3 &p ) const {
        const float x = cosine * p.x + sine * p.z;
        const float z = -sine * p.x + cosine * p.z;
        return { panel.along_x ? x : z, p.y, panel.along_x ? z : -x };
    }

    point3 position( const point3 &p ) const {
        point3 rotated = direction( { p.x + .36f, p.y, p.z } );
        rotated.x += tx - ( panel.along_x ? .36f : 0.f );
        rotated.z += tz + ( panel.along_x ? 0.f : .36f );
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
    const auto normal = quad_normal( a, b, d );
    sink.textured( false );
    sink.color( paint[0], paint[1], paint[2] );
    sink.begin( fp3d_geometry::primitive::quads );
    sink.normal( normal.x, normal.y, normal.z );
    for( const point3 &p : { a, b, c, d } ) {
        sink.point( p.x, p.y, p.z );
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



struct silhouette {
    enum class shape { wagon, sedan, hatchback, pickup, van };
    shape body_type = shape::wagon;
    bool usable = false;
    int x_min = 0, x_max = 0;
    int z_min = 0, z_max = 0;
    int roof_x_min = 0, roof_x_max = 0;
    float left = 0, right = 0;
    float roof_left = 0, roof_right = 0;
    bool front_glass = false;
    std::optional<int> rear_glass_row;
    float roof_rise = 0.f;
    std::optional<int> cargo_bulkhead;
    std::map<int, std::pair<int, int>> rows;

    float rise_at( int x ) const {
        return cargo_bulkhead && x >= *cargo_bulkhead ? .10f : roof_rise;
    }
};

silhouette build_silhouette( const vehicle_view &v, const shell_profile &profile )
{
    silhouette result;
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
    if( result.roof_rise > 0.f ) {
        result.body_type = silhouette::shape::van;
    }
    for( const part_view &part : v.parts ) {
        if( part.broken || part.open ) {
            continue;
        }
        if( part.kind == role::window && result.rows.count( result.roof_x_max ) &&
            result.rows.count( part.mount_x ) &&
            part.id.find( "windshield" ) != std::string::npos &&
            part.mount_x == result.roof_x_max + 1 ) {
            result.front_glass = true;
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
        return roof_supports( profile, x, z );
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
        return shape.z_max - shape.z_min == 3 && shape.front_glass && it->second.halfboard &&
               !it->second.door && x >= shape.roof_x_min && x <= shape.roof_x_max;
    }
    // In original 0.I compact car JSON the door and halfboard do NOT have
    // WINDOW, despite the native 2D tiles depicting car-side glazing.
    // For a real sealed cabin with an intact forward windshield, infer
    // translucent visual-only glazing. It has zero simulation/collision
    // effect and never replaces an explicitly broken native window.
    return shape.front_glass && x >= shape.roof_x_min &&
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

std::optional<glass_quad> end_glass( const vehicle_view &v, const shell_profile &profile,
                                   const silhouette &shape, const part_view &part )
{
    if( part.open || part.broken ) {
        return std::nullopt;
    }
    const bool front = shape.front_glass && part.mount_x == shape.roof_x_max + 1 &&
                       part.kind == role::window && part.id.find( "windshield" ) != std::string::npos;
    const bool rear = shape.rear_glass_row == part.mount_x &&
                      ( part.kind == role::window || ( part.kind == role::door && part.glazed_door ) );
    if( !front && !rear ) {
        return std::nullopt;
    }
    const int roof_row = front ? shape.roof_x_max : shape.roof_x_min;
    const auto [lo, hi] = shape.rows.at( part.mount_x );
    if( part.mount_y < lo || part.mount_y > hi ||
        !cabin_roof_supports( profile, shape, roof_row, part.mount_y ) ) {
        return std::nullopt;
    }
    const float left = native_side_at_row( v, shape, part.mount_x, false );
    const float right = native_side_at_row( v, shape, part.mount_x, true );
    const float roof_left = native_roof_edge_at_row( v, profile, shape, roof_row, false );
    const float roof_right = native_roof_edge_at_row( v, profile, shape, roof_row, true );
    const float z = part.mount_y - v.pivot_y;
    const float low_l = std::max( left + .08f, z - .50f );
    const float low_r = std::min( right - .08f, z + .50f );
    const auto roof_z = [&]( float edge ) {
        return roof_left + ( roof_right - roof_left ) * ( edge - left - .08f ) /
               ( right - left - .16f );
    };
    const float roof_x = roof_row - v.pivot_x + ( front ? .46f : -.46f );
    const bool short_deck = shape.body_type == silhouette::shape::sedan ||
                            shape.body_type == silhouette::shape::hatchback;
    const float edge_x = part.mount_x - v.pivot_x + ( front ? .50f : -.46f );
    const float base_x = front ? edge_x :
                         short_deck ? std::max( edge_x, roof_x - .74f ) : edge_x;
    const float base_y = front ? 1.02f : .95f;
    const float upper = 1.365f + shape.rise_at( roof_row );
    return glass_quad{ { {base_x, base_y, low_l}, {base_x, base_y, low_r},
                         {roof_x, upper, roof_z( low_r )}, {roof_x, upper, roof_z( low_l )} } };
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
                     ( part->kind == role::door && !part->glazed_door &&
                       part->id != "door_trunk" && part->id != "hddoor_trunk" ) );
}

bool upright_end_part( const silhouette &shape, const part_view &part )
{
    return shape.roof_rise > 0.f &&
           ( part.mount_x == shape.x_min || part.mount_x == shape.cargo_bulkhead ) &&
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
            const color3 panel_paint = panel && panel->kind == role::door ? paint :
                                       part_paint( panel, paint );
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
                box( x, skin_z, .62f, .060f, .31f, .48f, panel_edges );
            } else if( body && wheel_at( profile, ix, native_z ) ) {
                // Open wheel arch, with only a short sheet above the tire.
                box( x, skin_z, .99f, .060f, .68f, .86f, panel_paint );
                box( x - .45f, skin_z, .07f, .065f, .34f, .71f, panel_paint );
                box( x + .45f, skin_z, .07f, .065f, .34f, .71f, panel_paint );
                box( x, skin_z - ( side == 0 ? -.24f : .24f ), .99f, .055f, .33f, .73f,
                     { .19f, .20f, .21f } );
            } else if( halfboard ) {
                // V11: the tandem bike inherits a three-wide CAR body,
                // but its rear halfboards were incorrectly drawn only
                // to .59. This opened a large hole from the lower side
                // body up to the .852 cabin-glass seal, exposing the
                // rear centreline tire IN the passenger compartment.
                // Extend only this native narrow-bike FAIRING to the
                // .82 window waist. Never refill the upper side window.
                const float top = forebody ? .85f : ( profile.centerline_motorcycle_cabin || shape.roof_rise > 0.f ) ?
                                  belt : halfboard_top;
                box( x, skin_z, 1.005f, .072f, .31f, top, panel_paint );
                box( x, skin_z, 1.005f, .074f,
                        top - .045f, top, panel_edges );
            } else if( body ) {
                // Real closed lower side skin, below the window opening.
                box( x, skin_z, 1.005f, .072f, .31f, forebody ? .91f : belt, panel_paint );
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
            if( cell != profile.cells.end() && cell->second.door && !weak_skin ) {
                const float door_top = belt;
                draw_seam( { x - .495f, .34f, skin_z + outside },
                      { x - .495f, door_top, skin_z + outside }, dark );
                draw_seam( { x + .495f, .34f, skin_z + outside },
                      { x + .495f, door_top, skin_z + outside }, dark );
                draw_seam( { x - .48f, door_top, skin_z + outside },
                      { x + .48f, door_top, skin_z + outside }, edges );
                emit_door_handle( box, x + .23f, skin_z, .036f, side == 0 ? -1.f : 1.f );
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
            if( ( !rear_row && ix != shape.cargo_bulkhead ) || !shape.rows.count( ix ) ||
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
            const float x = ix - v.pivot_x - .46f;
            const float z = iz - v.pivot_y;
            const float rise = shape.rise_at( rear_row ? ix : ix - 1 );
            const bool lay_back = rear_row && ix + 1 == shape.roof_x_min &&
                                  cabin_roof_supports( profile, shape, ix + 1, iz );
            const bool solid = !rear_window && upright_wall( panel );
            const float top = ( cell.door_broken || cell.body_broken ) ? .49f :
                              !solid || lay_back ? .955f : 1.39f + rise;
            const color3 coating = part_paint( cell.door ? nullptr : panel, paint );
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
        const bool end = ix == ( nose ? shape.x_max : shape.x_min );
        const auto height = [&]( float edge ) {
            if( nose ) {
                const float start = shape.roof_x_max + ( shape.front_glass ? 1.50f : .50f ) - v.pivot_x;
                const float fraction = std::clamp( ( edge - start ) /
                                                   std::max( .5f, front - start ), 0.f, 1.f );
                return ( shape.front_glass ? 1.02f : .90f ) - .17f * fraction;
            }
            const float length = std::max( 1.f, shape.roof_x_min - v.pivot_x - .50f - rear );
            return .81f + .14f * std::clamp( ( edge - rear ) / length, 0.f, 1.f );
        };
        const color3 coating = panel->kind == role::door ? paint : part_paint( panel, paint );
        if( !cell.halfboard || nose ) {
            quad( {x - .50f, height( x - .50f ), z - .50f},
                  {x - .50f, height( x - .50f ), z + .50f},
                  {x + .50f, height( x + .50f ), z + .50f},
                  {x + .50f, height( x + .50f ), z - .50f}, coating );
        }
        if( nose ) {
            const auto &[lo, hi] = shape.rows.at( ix );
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
        if( end ) {
            const float cap = nose ? front : rear;
            box( cap, z, .12f, .96f, .35f, height( cap ), coating );
            box( cap + ( nose ? .035f : -.035f ), z, .10f, .96f, .32f, .47f, dark );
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
        lamp( part, tail ? rear - .060f : front + .060f, z, .075f,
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
    int roof_native_min_z = 0;
    int roof_native_max_z = 0;
    bool first_roof_column = true;
    for( const auto &[mount, cell] : profile.cells ) {
        if( !cell.roof || cell.broken_roof || !shape.rows.count( mount.first ) ) {
            continue;
        }
        roof_columns[mount.second].push_back( { mount.first, part_paint( cell.roof_art, paint ) } );
        if( first_roof_column ) {
            roof_native_min_z = roof_native_max_z = mount.second;
            first_roof_column = false;
        } else {
            roof_native_min_z = std::min( roof_native_min_z, mount.second );
            roof_native_max_z = std::max( roof_native_max_z, mount.second );
        }
    }
    roof_mask( true );
    for( const auto &[native_z, xs] : roof_columns ) {
        const auto bounds = [&]( int x ) {
            if( shape.roof_rise > 0.f ) {
                const auto [lo, hi] = cabin_roof_columns( shape, x );
                return std::make_pair( native_z == lo ?
                                       native_roof_edge_at_row( v, profile, shape, x, false ) :
                                       native_z - .50f - v.pivot_y, native_z == hi ?
                                       native_roof_edge_at_row( v, profile, shape, x, true ) :
                                       native_z + .50f - v.pivot_y );
            }
            return std::make_pair( native_z == roof_native_min_z ?
                                   shape.roof_left : native_z - .50f - v.pivot_y,
                                   native_z == roof_native_max_z ?
                                   shape.roof_right : native_z + .50f - v.pivot_y );
        };
        const auto roof_run = [&]( int lo, int hi, const color3 &roof_paint ) {
            const float rise = shape.rise_at( lo );
            const auto [z0, z1] = bounds( lo );
            const auto [left, right] = shape.roof_rise > 0.f ? cabin_roof_columns( shape, lo ) :
                                       std::make_pair( roof_native_min_z, roof_native_max_z );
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
                cabin_frame_beam( quad, {x1 - .04f, 1.355f + rise, z0},
                                  {x1 - .04f, 1.355f + rise, z1}, .10f, edges );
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
            // This structure is fixed to native chassis + roof. In
            // particular a door opening does NOT remove the B pillar:
            // only the leaf rotates via the original one_part() hinge.
            const auto &layout = cell->second;
            const float upper = roof_side_y + shape.rise_at( ix );
            if( shape.roof_rise > 0.f ) {
                const auto *panel = layout.door_art ? layout.door_art : layout.body_art;
                if( upright_wall( panel ) && !layout.window && !panel->open && !panel->broken ) {
                    const color3 coating = part_paint( layout.door ? nullptr : panel, paint );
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
        const bool front = run.row == shape.roof_x_max + 1;
        for( std::size_t i = 0; i < p.size(); ++i ) {
            if( front && i % 2 != 0 ) {
                continue; // the front glass and quarter pane meet without a divider
            }
            cabin_frame_beam( quad, p[i], p[( i + 1 ) % p.size()], i % 2 == 0 ? .07f : .034f, paint );
        }
        if( front ) {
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


template<typename Box>
void emit_cabin_seat( const vehicle_view &v, const part_view &part, const Box &box )
{
    const float x = float( part.mount_x - v.pivot_x );
    const float z = float( part.mount_y - v.pivot_y );
    const bool leather = part.id.find( "leather" ) != std::string::npos;
    const bool reclining = part.id.find( "reclining" ) != std::string::npos;
    // One modest seat per actual CDDA SEAT mount, viewed through the native
    // cab openings. No top-down 2D seat tile pasted onto the cushion.
    const color3 cloth = leather ? color3{ .27f, .23f, .21f } :
                         color3{ .31f, .32f, .34f };
    const color3 shade{ cloth[0] * .64f, cloth[1] * .64f,
                        cloth[2] * .64f };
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
        if( reclining ) {
            box( x - .26f, z, .10f, .30f, .96f, 1.08f, cloth );
        }
    }
}

template<typename Box>
bool emit_tall_cabin_part( const vehicle_view &v, const part_view &part, float rise,
                           const color3 &paint, const Box &box )
{
    const float x = part.mount_x - v.pivot_x;
    const float z = part.mount_y - v.pivot_y;
    const color3 steel{ .38f, .40f, .42f };
    const color3 trim{ .20f, .21f, .22f };
    const color3 material = part_paint( &part, paint );
    if( part.id == "aisle" || part.id == "trunk_floor" ) {
        const bool hatch = part.id == "trunk_floor";
        box( x, z, .998f, .82f, .349f, hatch ? .371f : .361f, trim );
        if( hatch ) {
            box( x, z, .88f, .74f, .37f, .375f, shade_paint( material, .65f ) );
        }
    } else if( part.id == "bed" || part.id == "metal_bench" ) {
        const bool bed = part.id == "bed";
        box( x, z, .87f, .77f, .35f, .46f, trim );
        box( x, z, .94f, .83f, .46f, part.broken ? .49f : .59f, bed ? material : steel );
        if( !part.broken ) {
            if( bed ) {
                box( x - .31f, z, .27f, .65f, .59f, .655f, shade_paint( material, .75f ) );
            } else {
                const auto panel = panel_at( v, part );
                box( x, z + panel.outward * .35f, .90f, .11f, .57f, .94f, steel );
            }
        }
    } else if( part.id == "veh_tools_kitchen" || part.id == "minifridge" ||
               part.id == "big_portable_fridge" || part.id == "big_portable_freezer" ||
               part.id == "chest_minifreezer" || part.id == "washing_machine" ||
               part.id == "dishwasher" ) {
        const bool kitchen = part.id == "veh_tools_kitchen";
        const float top = part.broken ? .55f : part.id == "big_portable_fridge" ? 1.27f : .89f;
        box( x, z, .82f, .78f, .35f, top, material );
        if( !part.broken ) {
            box( x, z, .85f, .80f, top, top + .055f, steel );
            for( float dz : { -.19f, .19f } ) {
                box( x, z + dz, kitchen ? .25f : .13f, .22f, top + .055f, top + .069f, trim );
            }
        }
    } else if( part.id == "veh_table" || part.id == "workbench" ) {
        for( float dx : { -.29f, .29f } ) {
            box( x + dx, z, .07f, .55f, .35f, .79f, steel );
        }
        box( x, z, .85f, .74f, .79f, .855f, material );
    } else if( part.id == "stowboard" ) {
        const auto panel = panel_at( v, part );
        box( x, z + panel.outward * .27f, .94f, .40f, 1.21f + rise, 1.28f + rise, material );
    } else if( part.id == "board" || part.id == "hdboard" ) {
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
                          float vertical_scale )
{
    const bool enclosed = vertical_scale > 1.f;
    const float x = float( part.mount_x - v.pivot_x ) + ( enclosed ? .49f : .32f );
    const float z = float( part.mount_y - v.pivot_y );
    constexpr float sine = .48f;
    constexpr float cosine = .877268f;
    const float radius = enclosed ? .184f : .215f;
    const float grip = enclosed ? .026f : .034f;
    const float height = enclosed ? .94f : 1.03f;
    const auto at = [&]( float across, float rise, float depth ) -> point3 {
        return { x + sine * rise - cosine * depth,
                 height + ( cosine * rise + sine * depth ) / vertical_scale, z + across };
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
        const point3 p = at( ( radius + grip * radial ) * across, ( radius + grip * radial ) * rise,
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
    const point3 mount = at( 0, -.066f, -.225f );
    cabin_frame_beam( quad, at( 0, 0, -.025f ), mount, .088f, column );
    cabin_frame_beam( quad, mount, { x + .10f, .25f, z }, .059f, column );
}


// Bicycle tyres have open centres and spokes, unlike the solid car wheel.
template<typename Sink, typename Beam, typename Box>
void emit_bicycle_wheel( Sink &sink, float x, float z, float radius, float half_width,
                        bool broken, const Beam &beam, const Box &box )
{
    radius *= broken ? .83f : 1.f;
    const float y = radius + .012f;
    sink.textured( false );
    for( int i = 0; i < 32; ++i ) {
        const float a = 2.f * pi * i / 32.f;
        const float b = 2.f * pi * ( i + 1 ) / 32.f;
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
    for( int i = 0; i < 12; ++i ) {
        const float a = 2.f * pi * i / 12.f;
        beam( {x, y, z},
                          {x + ( radius - .035f ) * std::cos( a ),
                           y + ( radius - .035f ) * std::sin( a ), z}, .009f, steel );
    }
    box( x, z, .065f, .10f, y - .035f, y + .035f, steel );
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
                emit( x, z, .83f, .095f, .19f, .28f, metal );
                emit( x, z, .095f, .83f, .19f, .28f, metal, art );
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
                float outward, const Box &box, float rise )
{
    if( rise > 0.f && part.open && part.id == "door_shutter" ) {
        box( 0, 0, .955f, .15f, 1.27f + rise, 1.39f + rise, coating );
        return;
    }
    if( part.broken ) {
        box( 0, 0, .82f, .085f, .33f, .59f, coating );
        box( -.34f, 0, .075f, .09f, .58f, 1.06f, metal );
    } else if( rise > 0.f && !part.glazed_door ) {
        const float top = upright_wall( &part ) ? 1.37f + rise : .95f;
        box( 0, 0, .94f, .082f, .35f, top, coating );
        emit_door_handle( box, .23f, 0.f, .05f, outward );
    } else {
        // In CDDA doors typically ALSO have WINDOW. That is an
        // upper transparent opening, not a full-height glass box.
        box( 0, 0, .86f, .10f, .34f, .88f, coating );
        box( 0, 0, .86f, .10f, 1.21f + rise, 1.29f + rise, coating );
        box( -.41f, 0, .07f, .10f, .87f, 1.28f + rise, coating );
        box( .41f, 0, .07f, .10f, .87f, 1.28f + rise, coating );
        emit_door_handle( box, .23f, 0.f, .05f, outward );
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
        case role::window:
        case role::door:
            if( part.open ) {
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
    return shape.roof_rise > 0.f && part.mount_x <= shape.roof_x_max &&
           ( part.variant.find( "vertical" ) != std::string::npos ||
             ( part.mount_x != shape.x_min && part.variant.find( "_edge" ) != std::string::npos ) );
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
        farthest_mount_squared = std::max( farthest_mount_squared, dx * dx + dy * dy );
    }
    const float extent = std::sqrt( farthest_mount_squared ) + 1.8f;
    return view.contains( rel.x() - camera.x,
                          rel.z() * fp3d_camera::floor_height + .73f - fp3d_camera::eye_height,
                          rel.y() - camera.y, extent );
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
        const float x = p.x() - camera.x;
        const float z = p.y() - camera.y;
        const float y = p.z() * fp3d_camera::floor_height - fp3d_camera::eye_height;
        return x * x + y * y + z * z;
    };
    std::sort( visible.begin(), visible.end(), [&]( const auto *a, const auto *b ) {
        return distance( a ) > distance( b );
    } );

    return visible;
}

} // namespace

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

gpu_vehicle_counts append_gpu_vehicle_geometry( const fp3d_snapshot::scene_snapshot &scene,
                            const fp3d_camera::pose &,
                            const fp3d_gpu_camera_math::matrix4 &, int, int,
                            fp3d_geometry::mesh &mesh,
                            std::vector<fp3d_geometry::draw_range> &ranges,
                            const tripoint_abs_ms *highlighted_cargo,
                            std::vector<gpu_vehicle_draw_group> *groups )
{
    gpu_vehicle_counts counts;
    std::vector<fp3d_geometry::draw_range> per_vehicle;
    for( const auto &v : scene.vehicles ) {
        fp3d_geometry::primitive_mesh_sink sink( mesh, groups ? per_vehicle : ranges );
        sink.highlight( highlighted_cargo && std::any_of( v.parts.begin(), v.parts.end(),
        [&]( const part_view &part ) {
            return part.native_position == *highlighted_cargo;
        } ) );
        const auto first = mesh.vertices.size();
        const auto profile = build_shell( v );
        const bool rolling_trash_can = is_rolling_trash_can( v );
        const bool compact_cart = !rolling_trash_can && !profile.enclosed && !profile.pedal_cycle &&
                                  uses_compact_cart_parts( v );
        const bool utility_cart = !compact_cart && uses_open_utility_cart_parts( v );
        const silhouette shape = build_silhouette( v, profile );
        const bool connected_shell = shape.usable && !utility_cart;
        const auto trike = connected_shell ? std::nullopt : reverse_trike_centerline( v );
        const auto motorcycle = profile.enclosed || profile.pedal_cycle ? std::nullopt :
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
            fp3d_geometry::vehicle_cuboid( sink, x, z, width, depth, bottom, top, color, decal );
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
        const auto bike_wheel = [&]( float x, float z, float radius, float half_width, bool broken ) {
            emit_bicycle_wheel( sink, x, z, radius, half_width, broken, bike_beam, emit );
        };
        if( connected_shell ) {
            const auto panel_seam = [&]( const point3 &a, const point3 &b, const color3 &paint ) {
                cabin_frame_beam( quad, a, b, .018f, paint );
            };
            emit_closed_silhouette( v, profile, shape, emit, quad, panel_seam, lamp,
            [&]( bool roof ) { sink.actor_roof_occluder( roof ); } );
            ++counts.connected_shells;
        }
        for( const auto &part : v.parts ) {
            if( part.kind == role::wheel || ( connected_shell && shell_covers( v, profile, shape, part ) ) ) {
                continue;
            }
            // Tag actual rendered roof surfaces, including surviving rails.
            // A missing roof tile never produces a solid mask.
            sink.actor_roof_occluder( part.kind == role::roof );
            const auto before = mesh.vertices.size();
            const float rise = shape.rise_at( part.mount_x );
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
            if( profile.enclosed && !utility_cart && part.kind == role::seat ) {
                emit_cabin_seat( v, part, emit );
                continue;
            }
            if( profile.enclosed && part.kind == role::other && part.id.find( "dashboard" ) != std::string::npos ) {
                emit( part.mount_x - v.pivot_x + .67f, part.mount_y - v.pivot_y,
                      .34f, .75f, .77f, .89f, { .16f, .16f, .18f } );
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
                if( part.id == "aisle_lights" ) {
                    if( has_roof ) {
                        lamp( part, x, z, .37f, .13f, 1.32f + rise, 1.37f + rise );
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
            if( !motorcycle && !modular.pedal_cycle && is_steering_wheel( part ) ) {
                emit_steering_wheel( sink, quad, v, part,
                                     profile.enclosed ? enclosed_cab_vertical_scale : 1.f );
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
                    const auto pane = modular_glass_quad( v, part, rise, tall_lateral );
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
                        emit_door( part, shade_paint( profile.paint, damage ),
                                   { .47f * damage, .50f * damage, .53f * damage },
                                   panel.panel.outward, emit, rise );
                    } else if( side_window ) {
                        emit_side_window( { .34f * damage, .45f * damage, .50f * damage }, emit );
                    } else {
                        const auto sticker = [&]( const auto &art, float width, float bottom, float top ) {
                            emit_door_sticker( sink, art, width, bottom, top );
                        };
                        emit_armor( part, { .47f * damage, .50f * damage, .53f * damage }, uv, emit, sticker );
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
            fp3d_geometry::vehicle_wheel( sink, x, z, broken, true,
                                          std::optional<fp3d_materials::uv_rect>{}, scale );
        };
        for( const auto &part : v.parts ) {
            if( part.kind != role::wheel ) {
                continue;
            }
            if( rolling_trash_can && part.id == "wheel_caster_large" ) {
                for( const float side : { -rolling_bin::wheel_z, rolling_bin::wheel_z } ) {
                    fp3d_geometry::vehicle_wheel( sink, part.mount_x - v.pivot_x + rolling_bin::wheel_x,
                                                  part.mount_y - v.pivot_y + side, part.broken, true,
                                                  std::optional<fp3d_materials::uv_rect>{}, rolling_bin::wheel_scale );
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
            const auto spec = wheel_placement( v, part, profile );
            const auto uv = fp3d_materials::lookup_gpu( fp3d_materials::vehicle_key( part ) );
            const float lateral = motorcycle ? sidecar_wheel_offset( v, part, *motorcycle ) :
                                  spec.lateral_offset;
            const float wheel_scale = scooter && part.id == "wheel_small" ? .78f :
                                      motorcycle && part.id == "wheel_motorbike_or" ? 1.08f : 1.f;
            fp3d_geometry::vehicle_wheel( sink, part.mount_x - v.pivot_x,
                                          part.mount_y - v.pivot_y + lateral,
                                          part.broken, spec.narrow || trike.has_value() || scooter, uv,
                                          wheel_scale );
            ++counts.wheels;
        }
        const vehicle_transform transform( v, scene, profile );
        for( size_t i = first; i < mesh.vertices.size(); ++i ) {
            auto &vertex = mesh.vertices[i];
            const auto [x, y, z] = vertex.position;
            const float scale = i < first_wheel_vertex ? transform.scale : 1.f;
            const point3 p = transform.position( { x, y, z }, scale );
            vertex.position = { p.x, p.y, p.z };
            const auto [nx, ny, nz] = vertex.normal;
            const float sy = ny / scale;
            const float length = std::hypot( nx, sy, nz );
            if( length > 0.f ) {
                vertex.normal = { ( transform.cosine * nx - transform.sine * nz ) / length, sy / length,
                                  ( transform.sine * nx + transform.cosine * nz ) / length };
            }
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
                                   std::vector<gpu_vehicle_draw_group> *groups )
{
    unsigned count = 0;
    std::vector<fp3d_geometry::draw_range> per_vehicle;
    for( const auto *v : visible_glass_vehicles( scene, view, camera ) ) {
        fp3d_geometry::primitive_mesh_sink sink( mesh, groups ? per_vehicle : ranges );
        const auto profile = build_shell( *v );
        const auto shape = build_silhouette( *v, profile );
        const vehicle_transform transform( *v, scene, profile );
        const auto append = [&]( glass_quad quad, const std::array<float, 4> &tint,
                                 const std::optional<fp3d_materials::uv_rect> &art = std::nullopt ) {
            for( auto &point : quad ) {
                point = transform.position( point, transform.scale );
            }
            emit_glass_quad( sink, quad, clear_tint ? *clear_tint : tint, art );
            ++count;
        };
        if( shape.usable ) {
            const auto eye = transform.local_eye( camera );
            for( const auto &pane : closed_glass_panes( *v, profile, shape, eye ) ) {
                append( pane, { .29f, .46f, .56f, .32f } );
            }
        }
        for( const auto &part : v->parts ) {
            if( !has_glazing( part ) ) {
                continue;
            }
            if( shape.usable && ( end_glass( *v, profile, shape, part ) ||
                ( shape.rows.count( part.mount_x ) &&
                  has_visual_side_glass( profile, shape, part.mount_x, part.mount_y ) &&
                  ( part.mount_y == shape.rows.at( part.mount_x ).first ||
                    part.mount_y == shape.rows.at( part.mount_x ).second ) ) ) ) {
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
