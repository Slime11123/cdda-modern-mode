#pragma once
#ifndef CATA_SRC_FP3D_UPSCALE_HISTORY_H
#define CATA_SRC_FP3D_UPSCALE_HISTORY_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "fp3d_upscale_motion.h"

namespace fp3d_upscale
{
enum class method : unsigned { off, fsr2, fsr3 };

struct dimensions {
    unsigned width = 0;
    unsigned height = 0;
    bool operator==( const dimensions &other ) const {
        return width == other.width && height == other.height;
    }
};

inline dimensions quality_resolution( dimensions display )
{
    // 1.5x Quality mode. Round to a whole pixel; workgroups handle the tail.
    return { std::max( 1u, static_cast<unsigned>( std::lround( display.width / 1.5 ) ) ),
             std::max( 1u, static_cast<unsigned>( std::lround( display.height / 1.5 ) ) ) };
}

inline float halton( unsigned index, unsigned base )
{
    float value = 0;
    float factor = 1;
    while( index ) {
        factor /= base;
        value += factor * ( index % base );
        index /= base;
    }
    return value;
}

struct camera_frame {
    matrix4 clip;
    std::array<double, 3> origin{};
    dimensions render;
    dimensions display;
    std::uint64_t tick_ms = 0;
    unsigned mode = 0; // Visual camera mode; not the upscaler mode.
    method effect = method::off;
    bool discontinuity = false;
    bool framegen = false;
};

struct camera_inputs {
    matrix4 raster;
    matrix4 reproject;
    std::array<float, 2> jitter{};
    std::array<float, 2> previous_jitter{};
    float frame_ms = 16.67f;
    bool reset = true;
};

class history
{
    public:
        camera_inputs prepare( const camera_frame &next ) const {
            const bool contiguous = previous_ && !next.discontinuity &&
                                    ( next.effect != method::off || next.framegen ) &&
                                    next.effect == previous_->effect && next.mode == previous_->mode &&
                                    next.framegen == previous_->framegen &&
                                    next.render == previous_->render && next.display == previous_->display &&
                                    next.tick_ms >= previous_->tick_ms &&
                                    next.tick_ms - previous_->tick_ms <= 150;
            unsigned phase_count = 8;
            if( next.render.width ) {
                const double ratio = static_cast<double>( next.display.width ) / next.render.width;
                phase_count = static_cast<unsigned>( std::clamp( 8. * ratio * ratio, 8., 128. ) );
            }
            const unsigned index = contiguous ? ( presented_ % phase_count ) + 1 : 1;
            camera_inputs result;
            if( next.effect != method::off ) {
                result.jitter = { halton( index, 2 ) - .5f, halton( index, 3 ) - .5f };
            }
            result.raster = jittered( next.clip, result.jitter[0], result.jitter[1],
                                     next.render.width, next.render.height );
            if( contiguous ) {
                const std::array<float, 3> shift{
                    static_cast<float>( next.origin[0] - previous_->origin[0] ),
                    static_cast<float>( next.origin[1] - previous_->origin[1] ),
                    static_cast<float>( next.origin[2] - previous_->origin[2] )
                };
                if( const auto projected = previous_from_current( result.raster, previous_->clip, shift ) ) {
                    result.reproject = *projected;
                    result.frame_ms = static_cast<float>( std::max<std::uint64_t>(
                                          1, next.tick_ms - previous_->tick_ms ) );
                    result.previous_jitter = previous_jitter_;
                    result.reset = false;
                    return result;
                }
            }
            if( const auto projected = previous_from_current( result.raster, next.clip, {} ) ) {
                result.reproject = *projected;
            }
            return result;
        }

        // Call only after both the chosen effect and GPU submission succeeded.
        void presented( const camera_frame &frame, const camera_inputs &inputs ) {
            if( frame.effect == method::off && !frame.framegen ) {
                clear();
            } else {
                previous_ = frame;
                previous_jitter_ = inputs.jitter;
                presented_ = inputs.reset ? 1 : presented_ + 1;
            }
        }
        void clear() {
            previous_.reset();
            presented_ = 0;
        }

    private:
        std::optional<camera_frame> previous_;
        unsigned presented_ = 0;
    std::array<float, 2> previous_jitter_{};
};
} // namespace fp3d_upscale
#endif // CATA_SRC_FP3D_UPSCALE_HISTORY_H
