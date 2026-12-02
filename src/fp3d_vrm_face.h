#pragma once
#ifndef CATA_SRC_FP3D_VRM_FACE_H
#define CATA_SRC_FP3D_VRM_FACE_H

#include <random>

#include "fp3d_vrm_expression.h"
#include "fp3d_vrm_renderer.h"
#include "fp3d_vrm_rotation.h"

namespace fp3d_vrm
{

class blink_clock
{
    public:
        explicit blink_clock( unsigned seed = 1 ) : rng_( seed ) {}

        float sample( std::uint64_t now, bool enabled, bool dead ) {
            if( dead || !enabled ) {
                next_.reset();
                second_ = false;
                return dead ? 1.f : 0.f;
            }
            if( !next_ ) {
                next_ = now + interval_( rng_ );
            }
            if( now < *next_ ) {
                return 0.f;
            }
            constexpr std::uint64_t close = 75;
            constexpr std::uint64_t hold = 40;
            constexpr std::uint64_t open = 105;
            const auto elapsed = now - *next_;
            if( elapsed < close ) {
                return ease( static_cast<float>( elapsed ) / close );
            }
            if( elapsed < close + hold ) {
                return 1.f;
            }
            if( elapsed < close + hold + open ) {
                return 1.f - ease( static_cast<float>( elapsed - close - hold ) / open );
            }
            if( !second_ && double_blink_( rng_ ) == 0 && elapsed < 350 ) {
                next_ = now + 115;
                second_ = true;
            } else {
                next_ = now + interval_( rng_ );
                second_ = false;
            }
            return 0.f;
        }

    private:
        static float ease( float value ) {
            return value * value * ( 3.f - 2.f * value );
        }

        std::minstd_rand rng_;
        std::uniform_int_distribution<unsigned> interval_{ 2000, 6000 };
        std::uniform_int_distribution<unsigned> double_blink_{ 0, 8 };
        std::optional<std::uint64_t> next_;
        bool second_ = false;
};

inline float map_look_angle( float angle, const angle_range &range )
{
    if( angle == 0.f ) {
        return 0.f;
    }
    const float t = range.input_max > 0.f ? std::min( std::abs( angle ) / range.input_max, 1.f ) : 1.f;
    const auto &keys = range.curve;
    if( keys.empty() ) {
        return t * range.output_scale;
    }
    // Unity stores each VRM 0.x key as time, value, incoming and outgoing tangents.
    for( std::size_t i = 4; i < keys.size(); i += 4 ) {
        const float start = keys[i - 4];
        const float end = keys[i];
        if( t > end || end <= start ) {
            continue;
        }
        const float u = std::max( t - start, 0.f ) / ( end - start );
        const float s = u * u * ( 3.f - 2.f * u );
        const float value = keys[i - 3] * ( 1.f - s ) + keys[i + 1] * s +
                            u * ( 1.f - u ) * ( end - start ) *
                            ( keys[i - 1] * ( 1.f - u ) - keys[i + 2] * u );
        return std::clamp( value, 0.f, 1.f ) * range.output_scale;
    }
    return std::clamp( keys[keys.size() - 3], 0.f, 1.f ) * range.output_scale;
}

inline vec4 eye_delta( float yaw, float pitch )
{
    constexpr float half_radians = 3.14159265359f / 360.f;
    yaw *= half_radians;
    pitch *= half_radians;
    return compose_rotation( { 0.f, std::sin( yaw ), 0.f, std::cos( yaw ) },
                             { std::sin( pitch ), 0.f, 0.f, std::cos( pitch ) } );
}

inline vec4 pose_world_rotation( const model &resource, std::uint32_t node,
                                 const std::vector<node_transform> *pose = nullptr )
{
    vec4 result = identity_rotation;
    for( std::optional<std::size_t> index = node; index; index = resource.nodes[*index].parent ) {
        const auto &local = pose ? ( *pose )[*index] : resource.nodes[*index].rest_transform;
        result = compose_rotation( local.rotation, result );
    }
    return normalized_rotation( compose_rotation( resource.orientation_to_vrm1, result ) );
}

class facial_motion
{
    public:
        void initialize( const model &resource, const expression_player &expressions, unsigned seed ) {
            blink_ = blink_clock( seed );
            blink_combined_ = expressions.has( "blink" );
            blink_left_ = expressions.has( "blinkLeft" );
            blink_right_ = expressions.has( "blinkRight" );
            for( unsigned i = 0; i < gaze_presets.size(); ++i ) {
                gaze_presets[i].second = expressions.has( gaze_presets[i].first );
            }
            const bool has_gaze_clips = std::any_of( gaze_presets.begin(), gaze_presets.end(),
            []( const auto &entry ) { return entry.second; } );
            for( unsigned i = 0; i < eyes_.size(); ++i ) {
                const auto found = resource.humanoid.find( i == 0 ? "leftEye" : "rightEye" );
                if( found != resource.humanoid.end() && !resource.nodes[found->second].matrix ) {
                    eyes_[i] = eye{ found->second, resource.nodes[found->second].rest_transform.rotation,
                                    pose_world_rotation( resource, found->second ) };
                }
            }
            const bool has_eyes = eyes_[0] || eyes_[1];
            if( !has_eyes && !has_gaze_clips ) {
                return;
            }
            const auto head = resource.humanoid.find( "head" );
            if( head == resource.humanoid.end() ) {
                return;
            }
            gaze_ = resource.gaze.value_or( look_at{} );
            const bool expression = has_gaze_clips && ( gaze_->use_expressions || !has_eyes );
            if( !resource.gaze || gaze_->use_expressions != expression ) {
                const angle_range defaults{ 90.f, expression ? 1.f : 10.f, {} };
                gaze_->horizontal_inner = gaze_->horizontal_outer = gaze_->vertical_up = gaze_->vertical_down = defaults;
            }
            if( !resource.gaze ) {
                gaze_->head_offset = { 0.f, .06f, 0.f };
            }
            gaze_->use_expressions = expression;
            anchor_ = gaze_->anchor.value_or( head->second );
            anchor_bind_ = pose_world_rotation( resource, anchor_ );
        }

        bool blink_supported() const {
            return blink_combined_ || blink_left_ || blink_right_;
        }

        const char *gaze_type() const {
            return !gaze_ ? "unavailable" : gaze_->use_expressions ? "expression" : "bone";
        }

        float blink_amount() const {
            return blink_amount_;
        }

        vec2 look_angles() const {
            return angles_;
        }

        void apply( std::uint64_t now, const face_view &view, const vec3 &offset, bool dead,
                    instance &avatar, expression_player &expressions ) {
            if( blink_supported() ) {
                blink_amount_ = blink_.sample( now, view.auto_blink, dead );
                if( blink_combined_ ) {
                    expressions.weight( "blink", blink_amount_ );
                } else {
                    expressions.weight( "blinkLeft", blink_amount_ );
                    expressions.weight( "blinkRight", blink_amount_ );
                }
            }
            if( !gaze_ ) {
                return;
            }
            const auto elapsed = last_ ? std::min<std::uint64_t>( now - *last_, 100 ) : 100;
            last_ = now;
            const bool track = view.eye_tracking && !dead;
            vec2 desired{};
            if( track && view.target ) {
                const auto &target = *view.target;
                desired = target_angles( avatar, { offset[0] - target[0], target[1] - offset[1],
                                                   offset[2] - target[2] } );
            }
            const float blend = track ? 1.f - std::exp( -static_cast<float>( elapsed ) / 60.f ) : 1.f;
            for( unsigned i = 0; i < desired.size(); ++i ) {
                angles_[i] += blend * ( desired[i] - angles_[i] );
                if( std::abs( desired[i] - angles_[i] ) < .02f ) {
                    angles_[i] = desired[i];
                }
            }
            apply_angles( avatar, expressions );
        }

    private:
        struct eye {
            std::uint32_t node;
            vec4 local_bind;
            vec4 world_bind;
        };

        vec2 target_angles( const instance &avatar, const vec3 &target ) const {
            const auto &resource = *avatar.resource();
            const auto &pose = avatar.pose();
            auto origin = gaze_->head_offset;
            for( std::optional<std::size_t> index = anchor_; index; index = resource.nodes[*index].parent ) {
                const auto &node = resource.nodes[*index];
                origin = transform_point( node.matrix.value_or( local_matrix( pose[*index] ) ), origin );
            }
            origin = rotate_vector( resource.orientation_to_vrm1, origin );
            const auto rotation = compose_rotation( anchor_bind_,
                                  inverse_rotation( pose_world_rotation( resource, anchor_, &pose ) ) );
            const auto direction = rotate_vector( rotation, { target[0] - origin[0],
                                                   target[1] - origin[1], target[2] - origin[2] } );
            constexpr float degrees = 180.f / 3.14159265359f;
            const float yaw = std::atan2( direction[0], std::max( 0.f, direction[2] ) ) * degrees;
            const float pitch = std::atan2( -direction[1], std::hypot( direction[0], direction[2] ) ) * degrees;
            return { yaw, pitch };
        }

        void apply_angles( instance &avatar, expression_player &expressions ) const {
            const auto &gaze = *gaze_;
            const auto yaw = angles_[0];
            const auto pitch = angles_[1];
            const auto vertical = map_look_angle( pitch, pitch > 0.f ? gaze.vertical_down : gaze.vertical_up );
            const auto outer = map_look_angle( yaw, gaze.horizontal_outer );
            if( gaze.use_expressions ) {
                const std::array<float, 4> weights{ yaw > 0.f ? outer : 0.f, yaw < 0.f ? outer : 0.f,
                                                    pitch < 0.f ? vertical : 0.f, pitch > 0.f ? vertical : 0.f };
                for( unsigned i = 0; i < gaze_presets.size(); ++i ) {
                    if( gaze_presets[i].second ) {
                        expressions.weight( gaze_presets[i].first, weights[i] );
                    }
                }
                return;
            }
            const auto inner = map_look_angle( yaw, gaze.horizontal_inner );
            constexpr float max_eye_rotation = 35.f;
            for( unsigned i = 0; i < eyes_.size(); ++i ) {
                if( const auto &eye = eyes_[i] ) {
                    const bool looks_outward = ( i == 0 ) == ( yaw > 0.f );
                    const auto mapped_yaw = std::copysign( std::min( looks_outward ? outer : inner,
                                            max_eye_rotation ), yaw );
                    const auto mapped_pitch = std::copysign( std::min( vertical, max_eye_rotation ), pitch );
                    const auto delta = eye_delta( mapped_yaw, mapped_pitch );
                    const auto local = compose_rotation( inverse_rotation( eye->world_bind ),
                                       compose_rotation( delta, eye->world_bind ) );
                    avatar.local_transform( eye->node ).rotation = normalized_rotation( compose_rotation( eye->local_bind,
                            local ) );
                }
            }
        }

        blink_clock blink_;
        bool blink_combined_ = false;
        bool blink_left_ = false;
        bool blink_right_ = false;
        float blink_amount_ = 0.f;
        std::array<std::optional<eye>, 2> eyes_;
        std::array<std::pair<std::string_view, bool>, 4> gaze_presets{ {
                { "lookLeft", false }, { "lookRight", false }, { "lookUp", false }, { "lookDown", false }
            }
        };
        std::optional<look_at> gaze_;
        std::uint32_t anchor_ = 0;
        vec4 anchor_bind_ = identity_rotation;
        std::optional<std::uint64_t> last_;
        vec2 angles_{};
};

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_FACE_H
