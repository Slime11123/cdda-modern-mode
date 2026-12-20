#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_PLAYBACK_H
#define CATA_SRC_FP3D_PLAYER_PLAYBACK_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include "fp3d_player_activity_playback.h"

namespace fp3d_player_model
{

struct successful_step {
    std::uint64_t at;
    player_action action;
    std::array<float, 2> direction{};
};

struct directed_stride {
    float rate = 1.f;
    float lower_body_yaw = 0.f;
};

inline directed_stride orient_stride( const std::array<float, 2> &step, float cosine, float sine )
{
    const float right = cosine * step[0] + sine * step[1];
    const float forward = sine * step[0] - cosine * step[1];
    if( std::hypot( right, forward ) < .5f ) {
        return {};
    }
    const float sideways = std::abs( right ) / std::hypot( right, forward );
    const float rate = ( forward < -.25f ? -1.f : 1.f ) * ( 1.f - .2f * sideways );
    constexpr float radians_to_degrees = 180.f / 3.14159265359f;
    return { rate, std::clamp( -.55f * radians_to_degrees * std::atan2( right, std::abs( forward ) ), -38.f, 38.f ) };
}

struct locomotion_input {
    std::optional<successful_step> step;
    std::optional<std::uint64_t> death;
    bool crouching = false;
    activity_input activities;

    // A death pose holds its last frame until the simulation confirms a new life.
    // Clear this actor's queued motions and its renderer together, once per death.
    template<typename ResetPlayback>
    void finish_death( ResetPlayback reset_playback ) {
        if( death ) {
            *this = {};
            reset_playback();
        }
    }
};

inline bool recent_player_step( const std::optional<successful_step> &step, const std::uint64_t now )
{
    if( !step || now < step->at ) {
        return false;
    }
    const auto action = step->action;
    const auto hold = action == player_action::run ? 190u : action == player_action::crouch_walk ? 340u : 260u;
    return now - step->at < hold;
}

// Simulation keeps its original clock. This only controls when a small idle
// avatar publishes the evaluated pose shared by its color and shadow passes.
class idle_pose_publication
{
    public:
        bool ready( std::uint64_t now, float height_pixels, bool idle ) {
            constexpr float small_avatar_pixels = 40.f;
            constexpr std::uint64_t small_avatar_interval_ms = 50;
            const bool limit = idle && height_pixels > 0.f && height_pixels < small_avatar_pixels;
            if( limit != limited_ ) {
                limited_ = limit;
                last_.reset();
            }
            return !limited_ || !last_ || now < *last_ || now - *last_ >= small_avatar_interval_ms;
        }

        void published( std::uint64_t now ) {
            last_ = now;
        }

    private:
        bool limited_ = false;
        std::optional<std::uint64_t> last_;
};

struct playback_pose {
    animation_sample sample;
    float fade = 1.f;
    bool changed = false;
};

class player_playback
{
    public:
        template<typename Clip>
        playback_pose update( std::uint64_t now, const locomotion_input &input,
                              const std::array<Clip, player_action_names.size()> &clips, float stride_rate = 1.f ) {
            const auto duration = [&]( player_action action ) {
                const float seconds = clips[static_cast<unsigned>( action )].duration;
                return std::isfinite( seconds ) && seconds > 0.f ? seconds : 1.f;
            };
            const float dt = previous_tick_ && now >= *previous_tick_ ? ( now - *previous_tick_ ) * .001f : 0.f;
            previous_tick_ = now;
            const auto target = desired( now, input );
            const bool changed = target != active_.action;
            active_.time += dt * ( moving( active_.action ) ? stride_rate : 1.f );
            if( changed ) {
                const float phase = moving( active_.action ) && moving( target ) ?
                                    wrap( active_.time, duration( active_.action ) ) / duration( active_.action ) : 0.f;
                if( target == player_action::death ) {
                    active_.time = input.death && now >= *input.death ? ( now - *input.death ) * .001f : 0.f;
                    fade_length_ = 0;
                } else {
                    fade_length_ = crouching( target ) != crouching( active_.action ) ? .19f : .12f;
                    active_.time = phase * duration( target );
                }
                active_.action = target;
                fade_elapsed_ = 0;
            } else {
                fade_elapsed_ = std::min( fade_length_, fade_elapsed_ + dt );
            }
            const float end = duration( active_.action );
            active_.time = active_.action == player_action::death ? std::min( active_.time, end ) :
                           wrap( active_.time, end );
            const float fade = fade_length_ == 0 ? 1.f : fade_elapsed_ / fade_length_;
            return { active_, fade * fade * ( 3.f - 2.f * fade ), changed };
        }

    private:
        static float wrap( float time, float duration ) {
            const float wrapped = std::fmod( time, duration );
            return wrapped < 0.f ? wrapped + duration : wrapped;
        }

        static bool moving( player_action action ) {
            return action == player_action::walk || action == player_action::run || action == player_action::crouch_walk;
        }

        static bool crouching( player_action action ) {
            return action == player_action::crouch_idle || action == player_action::crouch_walk;
        }

        player_action desired( std::uint64_t now, const locomotion_input &input ) const {
            if( input.death || active_.action == player_action::death ) {
                return player_action::death;
            }
            if( recent_player_step( input.step, now ) ) {
                const auto action = input.step->action;
                if( input.crouching == crouching( action ) ) {
                    return input.crouching ? player_action::crouch_walk :
                           action == player_action::run ? player_action::run : player_action::walk;
                }
            }
            return input.crouching ? player_action::crouch_idle : player_action::idle;
        }

        animation_sample active_;
        std::optional<std::uint64_t> previous_tick_;
        float fade_length_ = 0.f;
        float fade_elapsed_ = 0.f;
};

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_PLAYBACK_H
