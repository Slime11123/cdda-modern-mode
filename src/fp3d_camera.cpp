#include "fp3d_camera.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace fp3d_camera
{
float close_avatar_opacity( float eye_distance )
{
    // Leave even the closest regular zoom intact; fade when the boom is pushed nearer.
    constexpr float fully_visible_distance = .58f;
    constexpr float strongest_fade_distance = .25f;
    constexpr float minimum_opacity = .16f;
    if( eye_distance >= fully_visible_distance ) {
        return 1.f;
    }
    const float t = std::clamp( ( eye_distance - strongest_fade_distance ) /
                               ( fully_visible_distance - strongest_fade_distance ), 0.f, 1.f );
    return minimum_opacity + ( 1.f - minimum_opacity ) * t * t * ( 3.f - 2.f * t );
}

float open_structure_opacity( float orbit_distance )
{
    const float zoom = ( orbit_max_distance - orbit_distance ) /
                       ( orbit_max_distance - orbit_close_distance );
    const float t = std::clamp( ( zoom - .35f ) / .40f, 0.f, 1.f );
    return 1.f - .9f * t * t * ( 3.f - 2.f * t );
}

float zoom_orbit_distance( float distance, float wheel_steps )
{
    distance = std::clamp( distance, orbit_min_distance, orbit_max_distance );
    const float steps = ( distance - orbit_close_distance ) /
                        ( distance < orbit_close_distance ? .5f : 1.5f ) - wheel_steps;
    return std::clamp( orbit_close_distance + steps * ( steps < 0.f ? .5f : 1.5f ),
                       orbit_min_distance, orbit_max_distance );
}

float orbit_focus_height( float distance )
{
    const float t = std::clamp( ( orbit_close_distance - distance ) /
                               ( orbit_close_distance - orbit_min_distance ), 0.f, 1.f );
    return orbit_pivot_height + .85f * t * t * ( 3.f - 2.f * t );
}

namespace
{
constexpr float radians = 3.14159265358979323846f / 180;
}

float horizontal_tangent()
{
    return std::tan( horizontal_fov_degrees * radians / 2 );
}

float zoom_third_person_distance( float distance, float wheel_steps )
{
    return std::clamp( distance - .45f * wheel_steps, third_min_distance, third_max_distance );
}

pose third_person_pose( const offset &anchor, float yaw, float pitch, float distance )
{
    const float sy = std::sin( yaw * radians );
    const float cy = std::cos( yaw * radians );
    const float sp = std::sin( pitch * radians );
    const float cp = std::cos( pitch * radians );
    distance = std::clamp( distance, third_min_distance, third_max_distance );
    const float shoulder = .32f * std::min( distance / 1.5f, 1.f );
    return { yaw, pitch, { anchor.x - sy * cp * distance + cy * shoulder,
                           anchor.y + cy * cp * distance + sy * shoulder,
                           anchor.height + sp * distance } };
}

pose third_person_shoulder_pose( const offset &anchor, float yaw, float pitch, float distance,
                                 float aim_blend )
{
    auto view = third_person_pose( anchor, yaw, pitch, distance );
    const float blend = std::clamp( aim_blend, 0.f, 1.f );
    if( blend == 0.f ) {
        return view;
    }
    constexpr float aim_distance = .64f;
    constexpr float shoulder = .46f;
    const float sy = std::sin( yaw * radians );
    const float cy = std::cos( yaw * radians );
    const float sp = std::sin( pitch * radians );
    const float cp = std::cos( pitch * radians );
    const offset eye{ anchor.x - sy * cp * aim_distance + cy * shoulder,
                      anchor.y + cy * cp * aim_distance + sy * shoulder,
                      anchor.height + sp * aim_distance - .10f };
    view.eye = { view.eye.x + ( eye.x - view.eye.x ) * blend,
                 view.eye.y + ( eye.y - view.eye.y ) * blend,
                 view.eye.height + ( eye.height - view.eye.height ) * blend };
    return view;
}

offset clip_camera_eye( const offset &anchor, const offset &desired,
                        const std::function<bool( const offset & )> &blocked )
{
    const float dx = desired.x - anchor.x;
    const float dy = desired.y - anchor.y;
    const float dz = desired.height - anchor.height;
    const float length = std::sqrt( dx * dx + dy * dy + dz * dz );
    const auto at = [&]( float t ) {
        return offset{ anchor.x + dx * t, anchor.y + dy * t, anchor.height + dz * t };
    };
    if( length <= .0001f || blocked( anchor ) ) { return anchor; }
    const int steps = std::max( 1, static_cast<int>( std::ceil( length / .10f ) ) );
    for( int i = 1; i <= steps; ++i ) {
        float high = static_cast<float>( i ) / steps;
        if( !blocked( at( high ) ) ) { continue; }
        float low = static_cast<float>( i - 1 ) / steps;
        for( int j = 0; j < 6; ++j ) {
            const float mid = ( low + high ) * .5f;
            if( blocked( at( mid ) ) ) { high = mid; } else { low = mid; }
        }
        return at( low );
    }
    return desired;
}

offset keep_first_person_wall_clearance( const offset &anchor, const offset &desired,
        const std::function<bool( int, int )> &solid_wall )
{
    // A 120-degree near plane extends about 0.40 tiles in XY once rotated.
    // Reserve a little more for pitch, so moving along a wall cannot push a
    // near-plane corner through the wall even if the optical center is clear.
    constexpr float clearance = .46f;
    const auto blocked = [&]( const offset &eye ) {
        const int min_x = static_cast<int>( std::floor( eye.x - clearance + .5f ) );
        const int min_y = static_cast<int>( std::floor( eye.y - clearance + .5f ) );
        const int max_x = static_cast<int>( std::floor( eye.x + clearance + .5f ) );
        const int max_y = static_cast<int>( std::floor( eye.y + clearance + .5f ) );
        for( int y = min_y; y <= max_y; ++y ) {
            for( int x = min_x; x <= max_x; ++x ) {
                const float dx = std::max( 0.f, std::abs( eye.x - x ) - .5f );
                const float dy = std::max( 0.f, std::abs( eye.y - y ) - .5f );
                if( dx * dx + dy * dy < clearance * clearance && solid_wall( x, y ) ) {
                    return true;
                }
            }
        }
        return false;
    };
    if( !blocked( desired ) || blocked( anchor ) ) {
        return desired;
    }
    return clip_camera_eye( anchor, desired, blocked );
}

pose third_person_aim_pose( const pose &view, const offset &anchor )
{
    const float sy = std::sin( view.yaw * radians );
    const float cy = std::cos( view.yaw * radians );
    const float sp = std::sin( view.pitch * radians );
    const float cp = std::cos( view.pitch * radians );
    const float forward = ( anchor.x - view.eye.x ) * sy * cp -
                          ( anchor.y - view.eye.y ) * cy * cp - ( anchor.height - view.eye.height ) * sp;
    const float advance = std::max( 0.f, forward );
    offset eye{ view.eye.x + advance * sy * cp, view.eye.y - advance * cy * cp,
                view.eye.height - advance * sp };
    const float dx = eye.x - anchor.x;
    const float dy = eye.y - anchor.y;
    const float dz = eye.height - anchor.height;
    const float length = std::sqrt( dx * dx + dy * dy + dz * dz );
    // Keep the reticle on the same ray as the offset shoulder view,
    // while keeping the interaction origin inside the avatar cell.
    constexpr float limit = .48f;
    if( length > limit ) {
        eye = { anchor.x + dx * limit / length, anchor.y + dy * limit / length,
                anchor.height + dz * limit / length };
    }
    return { view.yaw, view.pitch, eye };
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

frustum::frustum( float yaw, float pitch, float aspect, float far ) :
    cos_yaw( std::cos( yaw * radians ) ), sin_yaw( std::sin( yaw * radians ) ),
    cos_pitch( std::cos( pitch * radians ) ), sin_pitch( std::sin( pitch * radians ) ),
    far_distance( far ),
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
    return accepts( side, up, depth, radius );
}

frustum::level_bounds frustum::project_level( float half_width ) const
{
    // A linear function ax+bz reaches its extrema at opposite corners.
    // There is no displacement along the vertical world axis.
    const float forward = half_width * ( std::abs( sin_yaw ) + std::abs( cos_yaw ) );
    const float h = cos_pitch * tan_horizontal;
    const float v = cos_pitch * tan_vertical;
    return {
        forward * std::abs( cos_pitch ),
        half_width * ( std::abs( h * sin_yaw + cos_yaw ) + std::abs( -h * cos_yaw + sin_yaw ) ),
        half_width * ( std::abs( h * sin_yaw - cos_yaw ) + std::abs( -h * cos_yaw - sin_yaw ) ),
        forward * std::abs( v + sin_pitch ),
        forward * std::abs( v - sin_pitch )
    };
}

frustum::cell_group frustum::classify_cells( float x, float y, float z, const level_bounds &bounds,
        float minimum_radius, float maximum_radius ) const
{
    const float forward = sin_yaw * x - cos_yaw * z;
    const float depth = cos_pitch * forward - sin_pitch * y;
    // Leave contact with a clip plane to the individual sphere tests, including
    // rounding from subtracting the camera position before or after the offset.
    const float error = 16.f * std::numeric_limits<float>::epsilon() *
                        ( 1.f + std::abs( x ) + std::abs( y ) + std::abs( z ) + maximum_radius + bounds.depth );
    const float outer = maximum_radius + error;
    const float inner = minimum_radius - error;
    const float end = std::min( depth - near_clip, far_distance - depth );
    if( end + bounds.depth < -outer ) {
        return cell_group::outside;
    }
    const float side = cos_yaw * x + sin_yaw * z;
    const float left = depth * tan_horizontal + side;
    const float right = depth * tan_horizontal - side;
    if( std::min( left + bounds.left, right + bounds.right ) < -outer * horizontal_margin ) {
        return cell_group::outside;
    }
    const float up = cos_pitch * y + sin_pitch * forward;
    const float lower = depth * tan_vertical + up;
    const float upper = depth * tan_vertical - up;
    if( std::min( lower + bounds.lower, upper + bounds.upper ) < -outer * vertical_margin ) {
        return cell_group::outside;
    }
    const bool all = end - bounds.depth >= -inner &&
                     std::min( left - bounds.left, right - bounds.right ) >= -inner * horizontal_margin &&
                     std::min( lower - bounds.lower, upper - bounds.upper ) >= -inner * vertical_margin;
    return all ? cell_group::all_candidates : cell_group::partial;
}

bool frustum::accepts( float side, float up, float depth, float radius ) const
{
    return depth + radius >= near_clip && depth - radius <= far_distance &&
           std::abs( side ) <= depth * tan_horizontal + radius * horizontal_margin &&
           std::abs( up ) <= depth * tan_vertical + radius * vertical_margin;
}

bool frustum::intersects_shadow( float x, float y, float z, float radius,
                                 const std::array<float, 3> &toward_light,
                                 std::optional<float> receiver_floor ) const
{
    const float side = cos_yaw * x + sin_yaw * z;
    const float forward = sin_yaw * x - cos_yaw * z;
    const float up = cos_pitch * y + sin_pitch * forward;
    const float depth = cos_pitch * forward - sin_pitch * y;
    const float shadow_side = -cos_yaw * toward_light[0] - sin_yaw * toward_light[2];
    const float shadow_forward = -sin_yaw * toward_light[0] + cos_yaw * toward_light[2];
    const float shadow_up = -cos_pitch * toward_light[1] + sin_pitch * shadow_forward;
    const float shadow_depth = cos_pitch * shadow_forward + sin_pitch * toward_light[1];
    float enter = 0.f;
    // Beyond this point the entire shadow bound lies below the receivers.
    float exit = receiver_floor && toward_light[1] > 0.f ?
                 ( y + radius - *receiver_floor ) / toward_light[1] :
                 std::numeric_limits<float>::infinity();
    // Clip the shadow ray against the planes expanded by the caster radius.
    const auto clip = [&]( float start, float rate ) {
        if( rate > 0.f ) {
            enter = std::max( enter, -start / rate );
        } else if( rate < 0.f ) {
            exit = std::min( exit, -start / rate );
        } else if( start < 0.f ) {
            return false;
        }
        return enter <= exit;
    };
    const float horizontal = depth * tan_horizontal + radius * horizontal_margin;
    const float vertical = depth * tan_vertical + radius * vertical_margin;
    return clip( depth + radius - near_clip, shadow_depth ) &&
           clip( far_distance - depth + radius, -shadow_depth ) &&
           clip( horizontal + side, shadow_depth * tan_horizontal + shadow_side ) &&
           clip( horizontal - side, shadow_depth * tan_horizontal - shadow_side ) &&
           clip( vertical + up, shadow_depth * tan_vertical + shadow_up ) &&
           clip( vertical - up, shadow_depth * tan_vertical - shadow_up );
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

pose orbit_pose( const orbit &view, float pivot_x, float pivot_y, float elevation )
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
    result.eye.height = orbit_focus_height( distance ) + sp * distance + elevation;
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

follower::axis_sample follower::sample_axis( double start, double end, double velocity,
        unsigned now ) const
{
    // Analytic critically damped spring: independent of rendering frequency.
    const double t = ( now - started ) * .001;
    const double error = start - end;
    const double c = velocity + response * error;
    const double decay = std::exp( -response * t );
    const double remaining = ( error + c * t ) * decay;
    const double speed = ( velocity - response * c * t ) * decay;
    if( std::abs( remaining ) < .0001 && std::abs( speed ) < .001 ) {
        return { end, 0 };
    }
    return { end + remaining, speed };
}

offset follower::relative_to( const tripoint_abs_ms &origin, unsigned now ) const
{
    if( !initialized ) {
        return {};
    }
    if( continuous_follow ) {
        return { static_cast<float>( sample_axis( start_x, target.x(), velocity_x, now ).position - origin.x() ),
                 static_cast<float>( sample_axis( start_y, target.y(), velocity_y, now ).position - origin.y() ) };
    }
    const double t = std::min( 1.0, static_cast<double>( now - started ) / duration );
    return { static_cast<float>( start_x + ( target.x() - start_x ) * t - origin.x() ),
             static_cast<float>( start_y + ( target.y() - start_y ) * t - origin.y() ) };
}

void follower::confirm( const tripoint_abs_ms &position, unsigned now, bool smooth,
                        bool continuous )
{
    if( initialized && position == target ) {
        return;
    }
    const tripoint_rel_ms delta = position - target;
    const unsigned interval = now - started;
    if( !initialized || !smooth || delta.z() != 0 || std::abs( delta.x() ) > 1 ||
        std::abs( delta.y() ) > 1 ) {
        start_x = position.x();
        start_y = position.y();
        velocity_x = velocity_y = 0;
        response = 24;
    } else if( continuous && continuous_follow ) {
        const auto x = sample_axis( start_x, target.x(), velocity_x, now );
        const auto y = sample_axis( start_y, target.y(), velocity_y, now );
        start_x = x.position;
        start_y = y.position;
        velocity_x = x.velocity;
        velocity_y = y.velocity;
        // Adapt to confirmed step cadence, not keyboard intent or frame count.
        if( interval >= 25 && interval <= 350 ) {
            const double desired = std::clamp( 3000.0 / interval, 14.0, 38.0 );
            response += ( desired - response ) * .35;
        } else if( interval > 350 ) {
            response = 24;
        }
    } else {
        const offset current = relative_to( target, now );
        start_x = target.x() + current.x;
        start_y = target.y() + current.y;
        velocity_x = velocity_y = 0;
        response = 24;
    }
    continuous_follow = continuous;
    duration = initialized ? std::clamp( interval, 25u, 100u ) : 100;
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
    if( initialized && target.continuous == seat.continuous && target.world_x == seat.world_x &&
        target.world_y == seat.world_y && target.eye == seat.eye &&
        target.vehicle_angle == seat.vehicle_angle &&
        target.mount_x == seat.mount_x && target.mount_y == seat.mount_y &&
        target.storey == seat.storey ) {
        target.driver = seat.driver;
        target.seated = seat.seated;
        target.moving = seat.moving;
        return 0.0f;
    }
    const bool same_seat = initialized && target.continuous == seat.continuous &&
                           target.mount_x == seat.mount_x &&
                           target.mount_y == seat.mount_y && target.storey == seat.storey &&
                           std::abs( target.world_x - seat.world_x ) <= 2.0 &&
                           std::abs( target.world_y - seat.world_y ) <= 2.0;
    const float heading_delta = same_seat ?
                                std::remainder( seat.vehicle_angle - target.vehicle_angle, 360.0f ) :
                                0.0f;
    // Continuous poses already include vehicle travel and movement in the cabin.
    if( same_seat && !seat.continuous ) {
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
