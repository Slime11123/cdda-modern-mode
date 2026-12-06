#pragma once
#ifndef CATA_SRC_FP3D_VRM_PLACEMENT_H
#define CATA_SRC_FP3D_VRM_PLACEMENT_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "fp3d_vrm_animation.h"

namespace fp3d_vrm
{

using player_cell = std::array<int, 3>;

// A confirmed attack briefly takes priority over pointer look and pending step yaw.
class overhead_melee_facing
{
    public:
        struct pose {
            vec3 target;
            float heading;
        };

        bool queue( const vec3 &target, const std::uint64_t now ) {
            if( target[0] == 0.f && target[2] == 0.f ) {
                return false;
            }
            constexpr float degrees = 180.f / 3.14159265359f;
            pose_ = pose{ target, std::atan2( target[0], -target[2] ) * degrees };
            queued_ = now;
            presented_.reset();
            return true;
        }

        std::optional<pose> sample( const bool overhead, const std::uint64_t now ) const {
            if( !overhead || !pose_ ) {
                return std::nullopt;
            }
            const auto start = presented_.value_or( queued_ );
            const auto age = now >= start ? now - start : 0;
            return age < ( presented_ ? 800u : 1200u ) ? pose_ : std::nullopt;
        }

        void presented( const std::uint64_t now ) {
            if( !presented_ && sample( true, now ) ) {
                presented_ = now;
            }
        }

    private:
        std::optional<pose> pose_;
        std::uint64_t queued_ = 0;
        std::optional<std::uint64_t> presented_;
};

class player_placement
{
    public:
        bool move( const player_cell &before, const player_cell &after, const player_action action,
                   const std::uint64_t now ) {
            const auto dx = static_cast<std::int64_t>( after[0] ) - before[0];
            const auto dz = static_cast<std::int64_t>( after[1] ) - before[1];
            if( before == after ) {
                return false;
            }
            if( before[2] != after[2] || std::abs( dx ) > 1 || std::abs( dz ) > 1 ) {
                relocate( after, now );
                return false;
            }
            if( cell_ != before ) {
                relocate( before, now );
            }

            const auto current = sample( now );
            step_owns_heading_ = drag_active_;
            cell_ = after;
            offset_ = { current.offset[0] - static_cast<float>( dx ), 0.f,
                        current.offset[2] - static_cast<float>( dz ) };
            // Retarget the current interpolation. Rapid steps can leave at most one diagonal of lag.
            const float length = std::hypot( offset_[0], offset_[2] );
            constexpr float max_lag = 1.41421356237f;
            if( length > max_lag ) {
                offset_[0] *= max_lag / length;
                offset_[2] *= max_lag / length;
            }
            constexpr float degrees = 180.f / 3.14159265359f;
            set_heading( std::atan2( static_cast<float>( dx ), -static_cast<float>( dz ) ) * degrees, now );
            started_ = now;
            duration_ = action == player_action::run ? 94 : action == player_action::crouch_walk ? 156 : 126;
            return true;
        }

        // Seed free-look with the last camera-facing heading, without rotating
        // the character back toward a stale movement direction.
        void preserve_heading( float heading, std::uint64_t now ) {
            start_heading_ = end_heading_ = std::remainder( heading, 360.f );
            heading_started_ = now;
        }

        bool observe_drag( const bool active, const std::optional<vec2> &target, const std::uint64_t now ) {
            if( !active ) {
                drag_active_ = false;
                step_owns_heading_ = false;
                return false;
            }
            drag_active_ = true;
            if( step_owns_heading_ ) {
                return false;
            }
            if( target && std::hypot( ( *target )[0], ( *target )[1] ) >= .5f ) {
                constexpr float degrees = 180.f / 3.14159265359f;
                set_heading( std::atan2( ( *target )[0], -( *target )[1] ) * degrees, now );
            }
            return true;
        }

        placement_frame update( const std::optional<player_cell> &actual, const std::uint64_t now ) {
            const bool relocated = actual != cell_;
            if( relocated ) {
                relocate( actual, now );
            }
            auto result = sample( now );
            result.relocated = relocated;
            return result;
        }

    private:
        static float blend( const std::uint64_t elapsed, unsigned duration ) {
            const auto t = std::min( static_cast<float>( elapsed ) / duration, 1.f );
            return t * t * ( 3.f - 2.f * t );
        }

        placement_frame sample( const std::uint64_t now ) const {
            const auto elapsed = now >= started_ ? now - started_ : 0;
            const auto turn_elapsed = now >= heading_started_ ? now - heading_started_ : 0;
            const float distance = 1.f - blend( elapsed, duration_ );
            const float angle = start_heading_ + blend( turn_elapsed, 120 ) *
                                std::remainder( end_heading_ - start_heading_, 360.f );
            return { { offset_[0] * distance, 0.f, offset_[2] * distance }, std::remainder( angle, 360.f ), false,
                     std::nullopt };
        }

        void set_heading( float heading, std::uint64_t now ) {
            if( std::remainder( heading - end_heading_, 360.f ) != 0.f ) {
                start_heading_ = sample( now ).heading;
                end_heading_ = heading;
                heading_started_ = now;
            }
        }

        void relocate( const std::optional<player_cell> &cell, const std::uint64_t now ) {
            const float heading = sample( now ).heading;
            cell_ = cell;
            offset_ = {};
            start_heading_ = heading;
            end_heading_ = heading;
            started_ = now;
            heading_started_ = now;
        }

        std::optional<player_cell> cell_;
        vec3 offset_{};
        float start_heading_ = 0.f;
        float end_heading_ = 0.f;
        std::uint64_t started_ = 0;
        std::uint64_t heading_started_ = 0;
        unsigned duration_ = 126;
        bool drag_active_ = false;
        bool step_owns_heading_ = false;
};

} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_PLACEMENT_H
