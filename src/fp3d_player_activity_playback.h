#pragma once
#ifndef CATA_SRC_FP3D_PLAYER_ACTIVITY_PLAYBACK_H
#define CATA_SRC_FP3D_PLAYER_ACTIVITY_PLAYBACK_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include "fp3d_player_actions.h"

namespace fp3d_player_model
{

struct activity_event {
    activity_action action;
    std::uint64_t sequence;
};

enum class magazine_change { none, insert, swap };

struct activity_input {
    std::optional<activity_action> full_body;
    std::optional<activity_action> upper_body;
    std::optional<activity_event> one_shot;
    bool stationary = true;
    std::optional<float> reload_progress;
    magazine_change magazine = magazine_change::none;
    activity_action reload_clip = activity_action::reload;
};

struct activity_sample {
    activity_action action = activity_action::swim;
    float time = 0.f;
    float weight = 0.f;
};

using activity_durations = std::array<float, activity_clips.size()>;
using activity_layers = std::array<activity_sample, 6>;

inline float aiming_weight( const activity_layers &layers )
{
    float blend = 0.f;
    for( const auto &sample : layers ) {
        if( sample.action == activity_action::aim || sample.action == activity_action::fire ||
            sample.action == activity_action::long_fire || sample.action == activity_action::long_aim ||
            sample.action == activity_action::bow_aim ||
            sample.action == activity_action::bow_release ) {
            blend += ( 1.f - blend ) * sample.weight;
        }
    }
    return blend;
}

inline float aiming_body_pitch( const activity_layers &layers, float view_pitch )
{
    return aiming_weight( layers ) * std::clamp( view_pitch * .8f, -45.f, 45.f );
}

inline bool rest_pose_action( activity_action action )
{
    return action == activity_action::lie_down || action == activity_action::sleep ||
           action == activity_action::get_up;
}

inline float upright_head_pitch( const activity_layers &layers, float pitch )
{
    float rest_weight = 0.f;
    for( const auto &sample : layers ) {
        if( rest_pose_action( sample.action ) ) {
            rest_weight += sample.weight;
        }
    }
    return pitch * ( 1.f - std::min( rest_weight, 1.f ) );
}

class activity_playback
{
    public:
        void change_held_item() {
            // Cancel only the previous prop's transient pose. Preserve movement,
            // unrelated interactions, and the sequence of the last consumed event.
            if( one_shot_.current ) {
                switch( one_shot_.current->action ) {
                    case activity_action::fire:
                    case activity_action::reload:
                    case activity_action::long_fire:
                    case activity_action::long_reload:
                    case activity_action::bow_release:
                    case activity_action::bow_ready:
                    case activity_action::crossbow_reload:
                        one_shot_ = layer{};
                        break;
                    default:
                        break;
                }
            }
        }

        activity_layers update( std::uint64_t now, const activity_input &input,
                                const activity_durations &durations, bool dead ) {
            if( dead ) {
                *this = activity_playback{};
                return {};
            }
            const float seconds = tick_ && now >= *tick_ ? std::min<std::uint64_t>( now - *tick_, 100 ) *
                                  .001f : 0.f;
            tick_ = now;
            activity_layers result{};
            update_full_body( input.full_body, input.stationary, durations, seconds, result.data() );
            update_persistent( upper_body_, input.upper_body, durations, seconds, result.data() + 2 );

            auto &shot = one_shot_;
            if( input.full_body == activity_action::sleep || input.full_body == activity_action::lie_down ) {
                shot = layer{};
                return result;
            }
            if( input.reload_progress && !input.full_body ) {
                // Sample the live activity directly. A paused or interrupted
                // activity must never leave a second, wall-clock clip playing.
                shot = layer{};
                if( input.one_shot ) {
                    seen_event_ = input.one_shot->sequence;
                }
                const float progress = std::clamp( *input.reload_progress, 0.f, 1.f );
                const float length = duration( durations, input.reload_clip );
                if( length > 0.f && progress < 1.f ) {
                    const float weight = std::min( { 1.f, progress * 12.f, ( 1.f - progress ) * 12.f } );
                    result[5] = { input.reload_clip, length * progress, weight };
                }
                return result;
            }
            shot.advance( seconds, durations, false );
            auto next = shot.current ? std::optional<activity_action>( shot.current->action ) :
                        std::nullopt;
            const bool finished = next && shot.current->time >= duration( durations, *next );
            if( finished ) {
                next.reset();
            }
            const bool triggered = input.one_shot && input.one_shot->sequence != seen_event_;
            const auto pickup = []( activity_action action ) {
                return action == activity_action::pick_up_low || action == activity_action::pick_up_high;
            };
            bool keep_pickup = false;
            if( triggered ) {
                seen_event_ = input.one_shot->sequence;
                const auto action = input.one_shot->action;
                keep_pickup = next && pickup( *next ) && pickup( action );
                if( !keep_pickup ) {
                    next = available( action, durations );
                }
            }
            const bool restart = triggered && !keep_pickup && next &&
                                 ( finished || !activity_clips[static_cast<unsigned>( *next )].loops );
            shot.select( next, restart );
            shot.write( result.data() + 4 );
            return result;
        }

    private:
        static float duration( const activity_durations &durations, activity_action action ) {
            return durations[static_cast<unsigned>( action )];
        }

        static std::optional<activity_action> available( std::optional<activity_action> action,
                const activity_durations &durations ) {
            if( action && duration( durations, *action ) > 0.f ) {
                return action;
            }
            return std::nullopt;
        }

        struct layer {
            static constexpr float blend_seconds = .14f;
            std::optional<activity_sample> current;
            std::optional<activity_sample> outgoing;
            float elapsed = 0.f;

            float blend() const {
                const float t = elapsed / blend_seconds;
                return t * t * ( 3.f - 2.f * t );
            }

            void advance( float dt, const activity_durations &durations, bool allow_loop = true ) {
                elapsed = std::min( blend_seconds, elapsed + dt );
                if( elapsed == blend_seconds ) {
                    outgoing.reset();
                }
                if( current ) {
                    const float length = duration( durations, current->action );
                    const bool loops = allow_loop &&
                                       activity_clips[static_cast<unsigned>( current->action )].loops;
                    const float next = current->time + dt;
                    current->time = loops && length > 0.f ? std::fmod( next, length ) :
                                    std::min( next, length );
                }
            }

            void select( std::optional<activity_action> next, bool restart = false ) {
                if( !restart && next == ( current ? std::optional<activity_action>( current->action ) :
                                          std::nullopt ) ) {
                    return;
                }
                if( current && ( !outgoing || blend() >= .5f ) ) {
                    outgoing = current;
                    outgoing->weight = blend();
                } else if( outgoing && !current ) {
                    outgoing->weight *= 1.f - blend();
                }
                current.reset();
                if( next ) {
                    current = activity_sample{ *next };
                }
                elapsed = 0.f;
            }

            void write( activity_sample *result ) const {
                if( outgoing ) {
                    result[0] = *outgoing;
                    // The incoming blend already reduces the outgoing contribution.
                    if( !current ) {
                        result[0].weight *= 1.f - blend();
                    }
                }
                if( current ) {
                    result[1] = *current;
                    result[1].weight = blend();
                }
            }
        };

        static void update_persistent( layer &state, std::optional<activity_action> next,
                                       const activity_durations &durations, float seconds,
                                       activity_sample *result ) {
            state.advance( seconds, durations );
            state.select( available( next, durations ) );
            state.write( result );
        }

        void update_full_body( std::optional<activity_action> requested, bool stationary,
                               const activity_durations &durations, float seconds, activity_sample *result ) {
            full_body_.advance( seconds, durations );
            const auto current = full_body_.current;
            auto next = available( requested, durations );
            const bool lying = requested == activity_action::sleep || requested == activity_action::lie_down;
            const bool finished = !current || current->time >= duration( durations, current->action );
            if( lying && current && current->action == activity_action::lie_down && !finished ) {
                next = current->action;
            } else if( lying && ( !current || !rest_pose_action( current->action ) ||
                                  current->action == activity_action::get_up ) ) {
                const auto lie_down = available( activity_action::lie_down, durations );
                next = lie_down ? lie_down : next;
            } else if( !lying && current && rest_pose_action( current->action ) &&
                       ( current->action != activity_action::get_up || !finished ) ) {
                const auto get_up = available( activity_action::get_up, durations );
                next = get_up ? get_up : next;
            }
            // The kneel intro and stand-up are from the same source as
            // kneeling work. Don't play either across a fall, swim, or bed transition.
            const bool wants_kneel = requested == activity_action::kneeling_work;
            const bool was_kneeling = current && ( current->action == activity_action::kneel_down ||
                                                  current->action == activity_action::kneeling_work );
            const bool rising_from_kneel = current && current->action == activity_action::stand_from_kneel;
            const bool can_kneel = !current || !rest_pose_action( current->action ) ||
                                   ( current->action == activity_action::get_up && finished );
            if( stationary && wants_kneel && can_kneel ) {
                if( current && ( current->action == activity_action::kneel_down || rising_from_kneel ) &&
                    !finished ) {
                    next = current->action;
                } else if( !was_kneeling ) {
                    if( const auto kneel = available( activity_action::kneel_down, durations ) ) {
                        next = kneel;
                    }
                }
            } else if( stationary && !requested && ( was_kneeling ||
                        ( rising_from_kneel && !finished ) ) ) {
                if( const auto rise = available( activity_action::stand_from_kneel, durations ) ) {
                    next = rise;
                }
            }
            full_body_.select( next );
            if( current && next &&
                ( ( current->action == activity_action::lie_down && *next == activity_action::get_up ) ||
                  ( current->action == activity_action::get_up && *next == activity_action::lie_down ) ) ) {
                // The two clips are the same motion in opposite directions.
                full_body_.current->time = duration( durations, *next ) *
                                           ( 1.f - current->time / duration( durations, current->action ) );
            }
            full_body_.write( result );
        }

        std::optional<std::uint64_t> tick_;
        std::optional<std::uint64_t> seen_event_;
        layer full_body_;
        layer upper_body_;
        layer one_shot_;
};

} // namespace fp3d_player_model

#endif // CATA_SRC_FP3D_PLAYER_ACTIVITY_PLAYBACK_H
