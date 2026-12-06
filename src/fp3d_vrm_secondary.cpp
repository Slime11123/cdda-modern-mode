#include "fp3d_vrm_secondary.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "fp3d_vrm_rotation.h"

namespace fp3d_vrm
{
namespace
{
constexpr float fixed_step = 1.f / 60.f;
constexpr unsigned max_steps = 4;
constexpr float radians = 3.14159265359f / 180.f;

vec3 add( const vec3 &a, const vec3 &b )
{
    return { a[0] + b[0], a[1] + b[1], a[2] + b[2] };
}

vec3 subtract( const vec3 &a, const vec3 &b )
{
    return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
}

vec3 scaled( const vec3 &v, float amount )
{
    return { v[0] * amount, v[1] * amount, v[2] * amount };
}

float dot( const vec3 &a, const vec3 &b )
{
    return std::inner_product( a.begin(), a.end(), b.begin(), 0.f );
}

vec3 limited_vector( const vec3 &v, float maximum )
{
    const float length_squared = dot( v, v );
    if( !std::isfinite( length_squared ) ) {
        return {};
    }
    return length_squared > maximum * maximum ? scaled( v, maximum / std::sqrt( length_squared ) ) : v;
}

vec3 accumulate_travel( vec3 pending, const vec3 &delta )
{
    const float distance = std::hypot( delta[0], delta[2] );
    if( distance > 1e-5f ) {
        const auto direction = scaled( delta, 1.f / distance );
        const float opposing = std::min( dot( pending, direction ), 0.f );
        // An unconsumed tile step is not physical momentum. Drop only the
        // component which would pull forward once the avatar reverses.
        pending = subtract( pending, scaled( direction, opposing ) );
        pending = limited_vector( add( pending, delta ), .10f );
    }
    return pending;
}

vec3 cross( const vec3 &a, const vec3 &b )
{
    return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
}

vec3 perpendicular( const vec3 &axis )
{
    return unit_vector( cross( axis, std::abs( axis[0] ) < .8f ? vec3{ 1.f, 0.f, 0.f } :
                               vec3{ 0.f, 1.f, 0.f } ) );
}

vec4 shortest_arc( const vec3 &from, const vec3 &to )
{
    const float cosine = std::clamp( dot( from, to ), -1.f, 1.f );
    if( cosine < -.999999f ) {
        const auto axis = perpendicular( from );
        return { axis[0], axis[1], axis[2], 0.f };
    }
    const auto axis = cross( from, to );
    return normalized_rotation( { axis[0], axis[1], axis[2], 1.f + cosine } );
}

vec3 translation_of( const matrix4 &matrix )
{
    return { matrix[12], matrix[13], matrix[14] };
}

std::optional<matrix4> inverse_affine( const matrix4 &matrix )
{
    const vec3 x{ matrix[0], matrix[1], matrix[2] };
    const vec3 y{ matrix[4], matrix[5], matrix[6] };
    const vec3 z{ matrix[8], matrix[9], matrix[10] };
    const auto yz = cross( y, z );
    const float determinant = dot( x, yz );
    if( !std::isfinite( determinant ) || std::abs( determinant ) < 1e-12f ) {
        return std::nullopt;
    }
    const auto rx = scaled( yz, 1.f / determinant );
    const auto ry = scaled( cross( z, x ), 1.f / determinant );
    const auto rz = scaled( cross( x, y ), 1.f / determinant );
    const auto origin = translation_of( matrix );
    return matrix4{ rx[0], ry[0], rz[0], 0.f, rx[1], ry[1], rz[1], 0.f,
                    rx[2], ry[2], rz[2], 0.f, -dot( rx, origin ), -dot( ry, origin ),
                    -dot( rz, origin ), 1.f };
}

float radius_scale( const matrix4 &matrix )
{
    return std::max( { std::hypot( matrix[0], matrix[1], matrix[2] ),
                       std::hypot( matrix[4], matrix[5], matrix[6] ),
                       std::hypot( matrix[8], matrix[9], matrix[10] ) } );
}

vec3 place_tail( const vec3 &root, const vec3 &candidate, float length, const vec3 &rest_direction )
{
    const auto delta = subtract( candidate, root );
    const float size = std::hypot( delta[0], delta[1], delta[2] );
    return add( root, size > 1e-7f && std::isfinite( size ) ? scaled( delta, length / size ) :
                scaled( rest_direction, length ) );
}

} // namespace

void secondary_motion::initialize( const model &resource )
{
    if( resource.constraints.empty() && resource.springs.empty() ) {
        return;
    }
    node_transform orientation;
    orientation.rotation = resource.orientation_to_vrm1;
    orientation_ = local_matrix( orientation );
    children_.resize( resource.nodes.size() );
    for( const auto node : resource.node_order ) {
        const auto parent = resource.nodes[node].parent;
        if( parent ) {
            children_[*parent].push_back( node );
        }
    }
    world_.resize( resource.nodes.size() );
    valid_world_.resize( resource.nodes.size() );
    work_.reserve( resource.nodes.size() );

    std::vector<bool> changed( resource.nodes.size() );
    for( const auto &constraint : resource.constraints ) {
        if( !resource.nodes[constraint.destination].matrix ) {
            constraints_.push_back( constraint );
            changed[constraint.destination] = true;
        }
    }

    if( !resource.springs.empty() ) {
        const auto bind = world_matrices( resource );
        std::vector<std::optional<spring_state>> by_node( resource.nodes.size() );
        std::size_t collision_pairs = 0;
        constexpr std::size_t max_collision_pairs = 65536;
        for( std::size_t c = 0; c < resource.springs.size(); ++c ) {
            const auto &chain = resource.springs[c];
            for( std::size_t i = 0; i < chain.joints.size(); ++i ) {
                const auto &joint = chain.joints[i];
                if( by_node[joint.node] || resource.nodes[joint.node].matrix ||
                    chain.colliders.size() > max_collision_pairs - collision_pairs ) {
                    continue;
                }
                vec3 tail;
                if( i + 1 < chain.joints.size() ) {
                    const auto inverse = inverse_affine( bind[joint.node] );
                    if( !inverse ) {
                        continue;
                    }
                    tail = transform_point( *inverse, translation_of( bind[chain.joints[i + 1].node] ) );
                } else if( chain.legacy_leaf ) {
                    const auto &children = children_[joint.node];
                    if( children.empty() ) {
                        tail = scaled( unit_vector( resource.nodes[joint.node].rest_transform.translation ), .07f );
                    } else {
                        const auto inverse = inverse_affine( bind[joint.node] );
                        if( !inverse ) {
                            continue;
                        }
                        tail = transform_point( *inverse, translation_of( bind[children.front()] ) );
                    }
                } else {
                    continue;
                }
                if( !( dot( tail, tail ) > 1e-10f ) ) {
                    continue;
                }
                collision_pairs += chain.colliders.size();
                auto &state = by_node[joint.node].emplace( spring_state{ joint, c, tail } );
                state.joint.gravity_direction = rotate_vector( resource.orientation_to_vrm1,
                                                state.joint.gravity_direction );
                changed[joint.node] = true;
            }
        }
        for( const auto node : resource.node_order ) {
            if( by_node[node] ) {
                springs_.push_back( *by_node[node] );
            }
        }
    }
    for( const auto node : resource.node_order ) {
        if( changed[node] ) {
            rotations_.push_back( { node, resource.nodes[node].rest_transform.rotation } );
        }
    }
}

std::size_t secondary_motion::spring_count() const
{
    return springs_.size();
}

std::size_t secondary_motion::constraint_count() const
{
    return constraints_.size();
}

float secondary_motion::spring_displacement() const
{
    return max_displacement_;
}

void secondary_motion::clear_frame_pose( instance &avatar )
{
    if( pose_applied_ ) {
        for( const auto &entry : rotations_ ) {
            avatar.local_transform( entry.node ).rotation = entry.rotation;
        }
        pose_applied_ = false;
    }
}

void secondary_motion::reset()
{
    for( auto &state : springs_ ) {
        state.seeded = false;
    }
    previous_tick_.reset();
    previous_tile_.reset();
    previous_position_.reset();
    pending_translation_ = {};
    pending_heading_ = 0.f;
    accumulator_ = 0.f;
    max_displacement_ = 0.f;
    pose_applied_ = false;
}

const matrix4 &secondary_motion::world( const instance &avatar, const std::uint32_t node )
{
    const auto &nodes = avatar.resource()->nodes;
    for( std::optional<std::size_t> i = node; i && !valid_world_[*i]; i = nodes[*i].parent ) {
        work_.push_back( static_cast<std::uint32_t>( *i ) );
    }
    while( !work_.empty() ) {
        const auto i = work_.back();
        work_.pop_back();
        const auto &description = nodes[i];
        world_[i] = multiply( description.parent ? world_[*description.parent] : orientation_,
                              description.matrix.value_or( local_matrix( avatar.pose()[i] ) ) );
        valid_world_[i] = true;
    }
    return world_[node];
}

void secondary_motion::invalidate( std::uint32_t node )
{
    work_.push_back( node );
    while( !work_.empty() ) {
        node = work_.back();
        work_.pop_back();
        if( valid_world_[node] ) {
            valid_world_[node] = false;
            work_.insert( work_.end(), children_[node].begin(), children_[node].end() );
        }
    }
}

void secondary_motion::constrain( instance &avatar, const constraint &binding )
{
    const auto &nodes = avatar.resource()->nodes;
    const auto &destination = nodes[binding.destination];
    const auto &rest = destination.rest_transform.rotation;
    vec4 target;
    if( binding.kind == constraint_kind::aim ) {
        const auto parent = destination.parent ? world( avatar, *destination.parent ) : orientation_;
        const auto inverse = inverse_affine( parent );
        if( !inverse ) {
            return;
        }
        const auto p = transform_point( *inverse, translation_of( world( avatar, binding.source ) ) );
        const auto delta = subtract( p, avatar.pose()[binding.destination].translation );
        if( !( dot( delta, delta ) > 1e-12f ) ) {
            return;
        }
        target = compose_rotation( shortest_arc( rotate_vector( rest, binding.axis ), unit_vector( delta ) ), rest );
    } else {
        const auto &source_rest = nodes[binding.source].rest_transform.rotation;
        auto delta = compose_rotation( inverse_rotation( source_rest ), avatar.pose()[binding.source].rotation );
        if( binding.kind == constraint_kind::roll ) {
            const auto to_destination = compose_rotation( inverse_rotation( rest ), source_rest );
            delta = compose_rotation( to_destination, compose_rotation( delta, inverse_rotation( to_destination ) ) );
            const auto swing = shortest_arc( binding.axis, rotate_vector( delta, binding.axis ) );
            delta = compose_rotation( inverse_rotation( swing ), delta );
        }
        target = compose_rotation( rest, delta );
    }
    avatar.local_transform( binding.destination ).rotation = interpolate_rotation( rest, target, binding.weight );
    invalidate( binding.destination );
}

void secondary_motion::simulate( instance &avatar, spring_state &state, const bool advance,
                                 const vec3 &translation, const float yaw_change, const vec4 &world_to_model,
                                 const vec3 &wind, bool publish )
{
    const auto &resource = *avatar.resource();
    const auto &joint = state.joint;
    const auto &chain = resource.springs[state.chain];
    auto &local = avatar.local_transform( joint.node );
    const matrix4 base = world( avatar, joint.node );
    const auto inverse_base = inverse_affine( base );
    if( !inverse_base ) {
        state.seeded = false;
        return;
    }
    const auto root = translation_of( base );
    const auto rest = transform_point( base, state.rest_tail );
    const auto rest_delta = subtract( rest, root );
    const float length = std::hypot( rest_delta[0], rest_delta[1], rest_delta[2] );
    if( !( length > 1e-5f && length <= 10.f ) ) {
        state.seeded = false;
        return;
    }
    const auto direction = scaled( rest_delta, 1.f / length );
    const auto center = chain.center ? world( avatar, *chain.center ) : orientation_;
    const auto inverse_center = chain.center ? inverse_affine( center ) : std::nullopt;
    if( !state.seeded ) {
        state.current = inverse_center ? transform_point( *inverse_center, rest ) : rest;
        state.previous = state.current;
        state.presented_delta = identity_rotation;
        state.seeded = true;
    }
    if( advance && !inverse_center ) {
        const float angle = yaw_change * radians * .5f;
        const vec4 spin{ 0.f, std::sin( angle ), 0.f, std::cos( angle ) };
        // Shift both samples by the same amount so rebasing the avatar does
        // not manufacture a Verlet velocity. Short strands must not receive
        // the same kick as a long hem when a full map tile is traversed.
        const auto rotated = rotate_vector( spin, state.current );
        const auto follow = limited_vector( add( subtract( rotated, state.current ),
                                             scaled( translation, -.22f ) ), length * .20f );
        state.current = add( state.current, follow );
        state.previous = add( state.previous, follow );
    }
    const auto current = inverse_center ? transform_point( center, state.current ) : state.current;
    const auto previous = inverse_center ? transform_point( center, state.previous ) : state.previous;
    vec3 next = current;
    if( advance ) {
        const auto inertial = limited_vector( scaled( subtract( current, previous ),
                                              std::clamp( 1.f - joint.drag, 0.f, .90f ) ), .24f * length );
        const auto stiff = scaled( direction, std::clamp( fixed_step * joint.stiffness, 0.f, .45f * length ) );
        const auto gravity = scaled( rotate_vector( world_to_model, joint.gravity_direction ),
                                     fixed_step * std::min( joint.gravity_power, 100.f ) );
        const auto external = limited_vector( add( gravity, wind ), .12f * length );
        next = add( current, add( inertial, add( stiff, external ) ) );
    }
    next = place_tail( root, next, length, direction );
    // Recovery from a sudden parent-pose change must not cross the joint
    // into an antiparallel pose. Collision resolution still takes priority.
    constexpr float minimum_rest_dot = .5f; // Limit free swing to 60 degrees.
    const auto next_direction = scaled( subtract( next, root ), 1.f / length );
    const float projected = dot( next_direction, direction );
    if( projected < minimum_rest_dot ) {
        const auto tangent = subtract( next_direction, scaled( direction, projected ) );
        const float tangent_squared = dot( tangent, tangent );
        const auto lateral = tangent_squared > 1e-10f ? scaled( tangent, 1.f / std::sqrt( tangent_squared ) ) :
                             perpendicular( direction );
        next = add( root, scaled( add( scaled( direction, minimum_rest_dot ),
                                      scaled( lateral, std::sqrt( 1.f - minimum_rest_dot * minimum_rest_dot ) ) ),
                                  length ) );
    }
    if( advance ) {
        const float hit_radius = joint.hit_radius * radius_scale( base );
        for( const auto index : chain.colliders ) {
            const auto &shape = resource.colliders[index];
            const auto &attached = world( avatar, shape.node );
            const auto start = transform_point( attached, shape.offset );
            auto closest = start;
            if( shape.tail ) {
                const auto line = subtract( transform_point( attached, *shape.tail ), start );
                const float length_squared = dot( line, line );
                if( length_squared > 1e-12f ) {
                    closest = add( start, scaled( line, std::clamp( dot( subtract( next, start ), line ) /
                                                  length_squared, 0.f, 1.f ) ) );
                }
            }
            const auto offset = subtract( next, closest );
            const float radius = shape.radius * radius_scale( attached ) + hit_radius;
            const float squared = dot( offset, offset );
            if( squared < radius * radius ) {
                const auto away = squared > 1e-12f ? unit_vector( offset ) : perpendicular( direction );
                next = place_tail( root, add( closest, scaled( away, radius ) ), length, direction );
            }
        }
    }
    const auto aim = unit_vector( transform_point( *inverse_base, next ) );
    // Solve in the node's scaled local axes. Rotation stays independent of length.
    const vec3 from_scaled{ state.rest_tail[0] * local.scale[0], state.rest_tail[1] * local.scale[1],
                           state.rest_tail[2] * local.scale[2] };
    const vec3 aim_scaled{ aim[0] * local.scale[0], aim[1] * local.scale[1], aim[2] * local.scale[2] };
    auto rotation = shortest_arc( unit_vector( from_scaled ), unit_vector( aim_scaled ) );
    const float cosine = std::clamp( std::abs( std::inner_product( state.presented_delta.begin(),
                                   state.presented_delta.end(), rotation.begin(), 0.f ) ), 0.f, 1.f );
    // A tail can jump across the joint when moving colliders or the animated
    // parent push it to the opposite side of the swing cone. Bound only these
    // exceptional corrections, relative to the last visible pose, even when
    // multiple fixed steps are needed for this frame.
    constexpr float max_half_angle = 15.f * radians;
    constexpr float minimum_cosine = .965925826f;
    const bool bound = cosine < minimum_cosine && std::all_of( local.scale.begin(),
                       local.scale.end(), []( float value ) { return std::abs( value ) > 1e-8f; } );
    if( bound ) {
        rotation = interpolate_rotation( state.presented_delta, rotation,
                                         max_half_angle / std::acos( cosine ) );
        const auto bounded = rotate_vector( rotation, from_scaled );
        next = transform_point( base, { bounded[0] / local.scale[0],
                                       bounded[1] / local.scale[1],
                                       bounded[2] / local.scale[2] } );
    }
    // Feed the bounded tail back to Verlet. In a render-only frame carry
    // both samples together rather than treating a correction as velocity.
    if( advance || bound ) {
        const auto sample = inverse_center ? transform_point( *inverse_center, next ) : next;
        state.previous = advance ? state.current : add( state.previous, subtract( sample, state.current ) );
        state.current = sample;
    }
    if( publish ) {
        state.presented_delta = rotation;
    }
    const auto difference = subtract( next, rest );
    max_displacement_ = std::max( max_displacement_, std::sqrt( dot( difference, difference ) ) );
    local.rotation = normalized_rotation( compose_rotation( local.rotation, rotation ) );
    invalidate( joint.node );
}

void secondary_motion::apply( instance &avatar, const std::uint64_t now, const secondary_view &view )
{
    if( rotations_.empty() ) {
        return;
    }
    const auto elapsed = previous_tick_ && now >= *previous_tick_ ? now - *previous_tick_ : 0;
    const bool physics_enabled = view.springs_enabled && view.physics_quality > 0;
    const auto position = view.planar_position && std::isfinite( ( *view.planar_position )[0] ) &&
                          std::isfinite( ( *view.planar_position )[1] ) ? view.planar_position : std::nullopt;
    if( elapsed > 250 || ( previous_tick_ && ( previous_tile_.has_value() != view.tile.has_value() ||
                              previous_position_.has_value() != position.has_value() ) ) ||
        !physics_enabled || view.relocated ) {
        reset();
    }
    if( previous_tile_ && view.tile ) {
        const auto dx = static_cast<std::int64_t>( ( *view.tile )[0] ) - ( *previous_tile_ )[0];
        const auto dy = static_cast<std::int64_t>( ( *view.tile )[1] ) - ( *previous_tile_ )[1];
        if( ( *view.tile )[2] != ( *previous_tile_ )[2] || std::abs( dx ) > 1 || std::abs( dy ) > 1 ) {
            reset();
        } else if( !position ) {
            pending_translation_ = accumulate_travel( pending_translation_,
                                   { static_cast<float>( dx ), 0.f, static_cast<float>( dy ) } );
        }
    }
    if( previous_position_ && position ) {
        const double east = ( *position )[0] - ( *previous_position_ )[0];
        const double south = ( *position )[1] - ( *previous_position_ )[1];
        if( std::hypot( east, south ) > 1.5 ) {
            reset();
        } else {
            pending_translation_ = accumulate_travel( pending_translation_,
                                   { static_cast<float>( east ), 0.f, static_cast<float>( south ) } );
        }
    }
    if( previous_tick_ && view.tile && std::isfinite( view.heading ) && std::isfinite( previous_heading_ ) ) {
        const float turn = std::remainder( view.heading - previous_heading_, 360.f );
        if( turn * pending_heading_ < 0.f ) {
            pending_heading_ = 0.f;
        }
        pending_heading_ = std::clamp( pending_heading_ + turn, -25.f, 25.f );
    }
    const bool active = previous_tick_.has_value() && physics_enabled;
    previous_tick_ = now;
    previous_tile_ = view.tile;
    previous_position_ = position;
    previous_heading_ = view.heading;
    for( auto &entry : rotations_ ) {
        entry.rotation = avatar.pose()[entry.node].rotation;
    }
    pose_applied_ = true;
    std::fill( valid_world_.begin(), valid_world_.end(), false );
    for( const auto &binding : constraints_ ) {
        constrain( avatar, binding );
    }
    if( !physics_enabled || springs_.empty() ) {
        return;
    }
    const unsigned step_limit = view.physics_quality == 1 ? 2 : view.physics_quality == 3 ? 6 : max_steps;
    accumulator_ = std::min( fixed_step * step_limit, accumulator_ + ( active ? elapsed * .001f : 0.f ) );
    const auto steps = std::min( step_limit, static_cast<unsigned>( accumulator_ / fixed_step ) );
    accumulator_ -= steps * fixed_step;
    const float angle = view.heading * radians * .5f;
    const vec4 world_to_model{ 0.f, std::sin( angle ), 0.f, std::cos( angle ) };
    const auto scene_direction_to_vrm = [&]( const vec3 &direction ) {
        const auto local = rotate_vector( world_to_model, direction );
        // skin_palette turns VRM1 forward (+Z) toward scene north (-Z).
        // Undo that 180-degree turn as well as the current avatar heading.
        return vec3{ -local[0], local[1], -local[2] };
    };
    const auto wind = scaled( scene_direction_to_vrm( view.wind ), fixed_step * .12f );
    for( auto &state : springs_ ) {
        state.base_rotation = avatar.pose()[state.joint.node].rotation;
    }
    for( unsigned step = 0; step < std::max( 1u, steps ); ++step ) {
        const bool advance = steps > 0;
        // Ease input out of the movement buffer on the physics clock; a tile
        // edge or a burst of render frames cannot inject a full step at once.
        const auto shift = advance ? limited_vector( scaled( pending_translation_, .45f ), .035f ) : vec3{};
        const auto local_shift = scene_direction_to_vrm( shift );
        const auto spin = advance ? std::clamp( pending_heading_ * .25f, -5.f, 5.f ) : 0.f;
        pending_translation_ = subtract( pending_translation_, shift );
        pending_heading_ -= spin;
        max_displacement_ = 0.f;
        for( auto &state : springs_ ) {
            // Subsequent fixed steps start from the animation plus the current joint's constraint.
            if( step > 0 ) {
                avatar.local_transform( state.joint.node ).rotation = state.base_rotation;
                invalidate( state.joint.node );
            }
            simulate( avatar, state, advance, local_shift, spin, world_to_model, wind,
                      step + 1 == std::max( 1u, steps ) );
        }
    }
}

} // namespace fp3d_vrm
