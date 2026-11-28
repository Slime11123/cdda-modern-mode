#include "fp3d_camera.h"

#include <algorithm>
#include <cmath>

namespace fp3d_camera
{
float open_structure_opacity( float orbit_distance )
{
    const float zoom = ( orbit_max_distance - orbit_distance ) /
                       ( orbit_max_distance - orbit_min_distance );
    const float t = std::clamp( ( zoom - .35f ) / .40f, 0.f, 1.f );
    return 1.f - .9f * t * t * ( 3.f - 2.f * t );
}

namespace
{
constexpr float radians = 3.14159265358979323846f / 180;
}

float horizontal_tangent()
{
    return std::tan( horizontal_fov_degrees * radians / 2 );
}

void view_transition::start( const pose &from, unsigned now )
{
    source = from;
    started = now;
    running = true;
}

bool view_transition::active( unsigned now ) const
{
    return running && now - started < duration;
}

pose view_transition::sample( const pose &target, unsigned now, float origin_x,
                              float origin_y ) const
{
    if( !active( now ) ) { return target; }
    const float t = ( now - started ) / static_cast<float>( duration );
    const float blend = t * t * ( 3.f - 2.f * t );
    const auto mix = [blend]( float from, float to ) {
        return from + ( to - from ) * blend;
    };
    return { source.yaw + std::remainder( target.yaw - source.yaw, 360.f ) * blend,
             mix( source.pitch, target.pitch ),
             { mix( source.eye.x + origin_x, target.eye.x ),
               mix( source.eye.y + origin_y, target.eye.y ),
               mix( source.eye.height, target.eye.height ) } };
}

void view_transition::reset()
{
    running = false;
}

std::optional<std::array<float, 2>> pointer_floor( const pose &camera, float aspect,
        float ndc_x, float ndc_y, float height )
{
    if( aspect <= 0 ) { return std::nullopt; }
    const float sy = std::sin( camera.yaw * radians );
    const float cy = std::cos( camera.yaw * radians );
    const float sp = std::sin( camera.pitch * radians );
    const float cp = std::cos( camera.pitch * radians );
    const float horizontal = ndc_x * horizontal_tangent();
    const float vertical = ndc_y * horizontal_tangent() / aspect;
    const float dz = -sp + cp * vertical;
    if( dz >= -.000001f ) { return std::nullopt; }
    const float distance = ( height - camera.eye.height ) / dz;
    if( distance < near_clip || distance > far_clip ) { return std::nullopt; }
    return std::array<float, 2>{
        camera.eye.x + distance * ( sy * cp + cy * horizontal + sp * sy * vertical ),
        camera.eye.y + distance * ( -cy * cp + sy * horizontal - sp * cy * vertical )
    };
}

frustum::frustum( float yaw, float pitch, float aspect ) :
    cos_yaw( std::cos( yaw * radians ) ), sin_yaw( std::sin( yaw * radians ) ),
    cos_pitch( std::cos( pitch * radians ) ), sin_pitch( std::sin( pitch * radians ) ),
    tan_horizontal( horizontal_tangent() ), tan_vertical( tan_horizontal / aspect ),
    horizontal_margin( std::sqrt( 1 + tan_horizontal * tan_horizontal ) ),
    vertical_margin( std::sqrt( 1 + tan_vertical * tan_vertical ) )
{
}

bool frustum::contains( float x, float y, float z, float radius ) const
{
    const float side = cos_yaw * x + sin_yaw * z;
    const float forward = sin_yaw * x - cos_yaw * z;
    const float up = cos_pitch * y + sin_pitch * forward;
    const float depth = cos_pitch * forward - sin_pitch * y;
    return depth + radius >= near_clip && depth - radius <= far_clip &&
           std::abs( side ) <= depth * tan_horizontal + radius * horizontal_margin &&
           std::abs( up ) <= depth * tan_vertical + radius * vertical_margin;
}

std::optional<std::array<float, 3>> project( const pose &camera, float aspect,
        float x, float height, float z )
{
    const float cy = std::cos( camera.yaw * radians );
    const float sy = std::sin( camera.yaw * radians );
    const float cp = std::cos( camera.pitch * radians );
    const float sp = std::sin( camera.pitch * radians );
    x -= camera.eye.x;
    height -= camera.eye.height;
    z -= camera.eye.y;
    const float forward = sy * x - cy * z;
    const float depth = cp * forward - sp * height;
    if( depth < near_clip || depth > far_clip || aspect <= 0 ) {
        return std::nullopt;
    }
    return std::array<float, 3>{ ( cy * x + sy * z ) / ( depth * horizontal_tangent() ),
           ( cp * height + sp * forward ) * aspect / ( depth * horizontal_tangent() ), depth };
}

tripoint_rel_ms movement( float yaw, int forward, int right )
{
    if( forward == 0 && right == 0 ) {
        return tripoint_rel_ms::zero;
    }
    constexpr double pi = 3.14159265358979323846;
    const double angle = yaw * pi / 180 + std::atan2( right, forward );
    int sector = static_cast<int>( std::lround( angle / ( pi / 4 ) ) ) % 8;
    sector = ( sector + 8 ) % 8;
    static const tripoint_rel_ms directions[] = {
        tripoint_rel_ms( 0, -1, 0 ), tripoint_rel_ms( 1, -1, 0 ),
        tripoint_rel_ms( 1, 0, 0 ), tripoint_rel_ms( 1, 1, 0 ),
        tripoint_rel_ms( 0, 1, 0 ), tripoint_rel_ms( -1, 1, 0 ),
        tripoint_rel_ms( -1, 0, 0 ), tripoint_rel_ms( -1, -1, 0 )
    };
    return directions[sector];
}

pose orbit_pose( const orbit &view, float pivot_x, float pivot_y )
{
    pose result;
    // Keep the stored angle stable but hand out a normalised azimuth so the
    // renderer and the pointer ray can never disagree by a full turn.
    result.yaw = static_cast<float>( std::remainder( view.azimuth, 360.0f ) );
    result.pitch = std::clamp( view.elevation, 5.0f, 89.0f );
    const float distance = std::clamp( view.distance, orbit_min_distance, orbit_max_distance );
    const float cp = std::cos( result.pitch * radians );
    const float sp = std::sin( result.pitch * radians );
    const float sy = std::sin( result.yaw * radians );
    const float cy = std::cos( result.yaw * radians );
    // forward = ( cp * sy, -sp, -cp * cy ) in (east, height, south); the eye sits
    // one distance behind the pivot along that direction.
    result.eye.x = pivot_x - cp * sy * distance;
    result.eye.y = pivot_y + cp * cy * distance;
    result.eye.height = orbit_pivot_height + sp * distance;
    return result;
}

void swing::start( unsigned now )
{
    active = true;
    started = now;
}

float swing::amount( unsigned now ) const
{
    const unsigned elapsed = now - started;
    if( !active || elapsed >= 300 ) {
        return 0;
    }
    // Fast forward strike (90 ms), followed by a slower return to rest.
    const float phase = elapsed <= 90 ? elapsed / 90.0f : ( 300 - elapsed ) / 210.0f;
    return .5f - .5f * std::cos( phase * 3.14159265358979323846f );
}

void swing::reset()
{
    active = false;
}

offset follower::relative_to( const tripoint_abs_ms &origin, unsigned now ) const
{
    if( !initialized ) {
        return {};
    }
    const double t = std::min( 1.0, static_cast<double>( now - started ) / duration );
    return { static_cast<float>( start_x + ( target.x() - start_x ) * t - origin.x() ),
             static_cast<float>( start_y + ( target.y() - start_y ) * t - origin.y() ) };
}

void follower::confirm( const tripoint_abs_ms &position, unsigned now, bool smooth )
{
    if( initialized && position == target ) {
        return;
    }
    const tripoint_rel_ms delta = position - target;
    if( !initialized || !smooth || delta.z() != 0 || std::abs( delta.x() ) > 1 ||
        std::abs( delta.y() ) > 1 ) {
        start_x = position.x();
        start_y = position.y();
    } else {
        const offset current = relative_to( target, now );
        start_x = target.x() + current.x;
        start_y = target.y() + current.y;
    }
    duration = initialized ? std::clamp( now - started, 25u, 100u ) : 100;
    target = position;
    started = now;
    initialized = true;
}

void follower::reset()
{
    initialized = false;
}

float rider_follower::confirm( const rider_pose &seat, unsigned now )
{
    if( initialized && target.world_x == seat.world_x &&
        target.world_y == seat.world_y && target.eye == seat.eye &&
        target.vehicle_angle == seat.vehicle_angle &&
        target.mount_x == seat.mount_x && target.mount_y == seat.mount_y &&
        target.storey == seat.storey ) {
        target.driver = seat.driver;
        return 0.0f;
    }
    const bool same_seat = initialized && target.mount_x == seat.mount_x &&
                           target.mount_y == seat.mount_y && target.storey == seat.storey &&
                           std::abs( target.world_x - seat.world_x ) <= 2.0 &&
                           std::abs( target.world_y - seat.world_y ) <= 2.0;
    const float heading_delta = same_seat ?
                                std::remainder( seat.vehicle_angle - target.vehicle_angle, 360.0f ) :
                                0.0f;
    if( same_seat ) {
        const float t = std::clamp( ( now - started ) / static_cast<float>( duration ),
                                    0.0f, 1.0f );
        const double smooth = t * t * ( 3.0 - 2.0 * t );
        begin_x += ( target.world_x - begin_x ) * smooth;
        begin_y += ( target.world_y - begin_y ) * smooth;
        begin_eye += ( target.eye - begin_eye ) * static_cast<float>( smooth );
    } else {
        begin_x = seat.world_x;
        begin_y = seat.world_y;
        begin_eye = seat.eye;
    }
    target = seat;
    started = now;
    duration = 90;
    initialized = true;
    return heading_delta;
}

offset rider_follower::relative_to( const tripoint_abs_ms &origin, unsigned now ) const
{
    if( !initialized ) {
        return {};
    }
    const float t = std::clamp( ( now - started ) / static_cast<float>( duration ),
                                0.0f, 1.0f );
    const float smooth = t * t * ( 3.0f - 2.0f * t );
    return {
        static_cast<float>( begin_x + ( target.world_x - begin_x ) * smooth - origin.x() ),
        static_cast<float>( begin_y + ( target.world_y - begin_y ) * smooth - origin.y() ),
        begin_eye + ( target.eye - begin_eye ) * smooth
    };
}

void rider_follower::reset()
{
    initialized = false;
}
} // namespace fp3d_camera
