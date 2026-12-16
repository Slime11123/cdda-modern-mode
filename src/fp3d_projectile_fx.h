#pragma once
#ifndef CATA_SRC_FP3D_PROJECTILE_FX_H
#define CATA_SRC_FP3D_PROJECTILE_FX_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include "fp3d_gpu_camera_math.h"

namespace fp3d_projectile_fx
{
enum class kind : unsigned { bullet, arrow, thrown, stream };
using position = std::array<float, 3>;
using point4 = std::array<float, 4>;

struct segment {
    point4 head;
    point4 tail;
    point4 color;
    point4 shape; // Half-width in pixels, shape index, opacity, overhead tracer flag.
};

constexpr unsigned limit = 12;
struct uniforms {
    point4 inverse_extent{};
    std::array<segment, limit> segments{};
};
static_assert( sizeof( uniforms ) == ( 1 + limit * 4 ) * 16 );

inline position sample_path( const std::vector<position> &path, float t )
{
    const float distance = std::clamp( t, 0.f, 1.f ) * ( path.size() - 1 );
    const auto index = std::min<std::size_t>( static_cast<std::size_t>( distance ), path.size() - 2 );
    position point{};
    for( unsigned axis = 0; axis < point.size(); ++axis ) {
        point[axis] = path[index][axis] + ( path[index + 1][axis] - path[index][axis] ) * ( distance - index );
    }
    return point;
}

// One clock for the tile renderer, the guest map and the depth-tested overhead view.
constexpr unsigned tracer_ms = 272;
struct tracer_frame {
    float head;
    float tail;
    float opacity;
};

inline tracer_frame tracer_at( std::uint64_t elapsed )
{
    const float t = std::min( 1.f, elapsed / static_cast<float>( tracer_ms ) );
    const float head = std::min( 1.f, .13f + 1.12f * t );
    return { head, std::max( .024f, head - .58f ), std::min( 1.f, 4.f * ( 1.f - t ) ) };
}

// Never join visible stretches across fog, a different floor or an unloaded map.
template<typename Path, typename Visible, typename Draw>
void visible_runs( const Path &path, Visible visible, Draw draw )
{
    std::size_t start = 0;
    for( std::size_t i = 0; i <= path.size(); ++i ) {
        if( i == path.size() || !visible( path[i] ) ) {
            if( i >= start + 2 ) {
                draw( start, i - 1 );
            }
            start = i + 1;
        }
    }
}

// Each strip fades from transparent at the tail to full color at the head.
// Offset perpendicular to the projected line, including for vertical shots.
template<typename Draw>
void tracer_strips( float x, float y, float tx, float ty, float tile_size,
                    const tracer_frame &frame, Draw draw )
{
    const float dx = tx - x;
    const float dy = ty - y;
    const float length = std::hypot( dx, dy );
    if( length < .01f || frame.opacity <= 0.f ) {
        return;
    }
    const float scale = std::clamp( tile_size / 96.f, .48f, 1.35f ) / length;
    const auto strip = [&]( float low, float high, int g, int b, int a ) {
        const auto vertex = [&]( float t, float side ) {
            return std::array<float, 2>{ x + dx * t - dy * scale * side, y + dy * t + dx * scale * side };
        };
        draw( vertex( frame.tail, low ), vertex( frame.head, low ), vertex( frame.head, high ),
              vertex( frame.tail, high ), g, b, static_cast<int>( a * frame.opacity ) );
    };
    strip( -6.5f, -3.5f, 165, 38, 36 );
    strip( -3.5f, -1.5f, 165, 38, 136 );
    strip( -1.5f, 1.5f, 245, 196, 252 );
    strip( 1.5f, 3.5f, 165, 38, 136 );
    strip( 3.5f, 6.5f, 165, 38, 36 );
}

inline unsigned duration( kind type, std::size_t steps, bool overhead = false )
{
    if( overhead && type == kind::bullet ) {
        return tracer_ms;
    }
    return type == kind::bullet ? 90 + 4 * std::min<std::size_t>( steps, 25 ) :
           145 + 12 * std::min<std::size_t>( steps, 19 );
}

inline std::optional<segment> sample( const std::vector<position> &path,
                                      const fp3d_gpu_camera_math::matrix4 &camera,
                                      kind type, std::uint64_t elapsed, bool overhead = false )
{
    if( path.size() < 2 ) {
        return std::nullopt;
    }
    const auto lifetime = duration( type, path.size() - 1, overhead );
    if( elapsed >= lifetime ) {
        return std::nullopt;
    }
    const float time = elapsed / static_cast<float>( lifetime );
    const float head_t = std::min( 1.f, .12f + time );
    const float tail_tiles = type == kind::bullet ? 2.2f : type == kind::arrow ? .85f : .48f;
    const float tail_t = std::max( .025f, head_t - tail_tiles / ( path.size() - 1 ) );
    const bool tracer = overhead && type == kind::bullet;
    const auto frame = tracer_at( elapsed );
    const auto straight = [&]( float t ) {
        position result{};
        for( unsigned i = 0; i < result.size(); ++i ) {
            result[i] = path.front()[i] + ( path.back()[i] - path.front()[i] ) * t;
        }
        return result;
    };
    const auto a = tracer ? straight( frame.head ) : sample_path( path, head_t );
    const auto b = tracer ? straight( frame.tail ) : sample_path( path, tail_t );
    auto head = camera.transform( a[0], a[1], a[2] );
    auto tail = camera.transform( b[0], b[1], b[2] );
    constexpr float minimum_w = .08f;
    if( head[3] < minimum_w && tail[3] < minimum_w ) {
        return std::nullopt;
    }
    if( head[3] < minimum_w || tail[3] < minimum_w ) {
        auto &near = head[3] < minimum_w ? head : tail;
        const auto &far = head[3] < minimum_w ? tail : head;
        const float fraction = ( minimum_w - near[3] ) / ( far[3] - near[3] );
        for( unsigned i = 0; i < near.size(); ++i ) {
            near[i] = near[i] + ( far[i] - near[i] ) * fraction;
        }
    }
    if( tracer ) {
        return segment{ head, tail, { 1.f, .647f, .149f, 1.f }, { 6.5f, 0.f, frame.opacity, 1.f } };
    }
    const float alpha = std::min( 1.f, ( 1.f - time ) * 3.f );
    const point4 color = type == kind::arrow ? point4{ 1.f, .93f, .70f, 1.f } :
                         type == kind::thrown ? point4{ .88f, .92f, 1.f, 1.f } :
                         type == kind::stream ? point4{ 1.f, .43f, .12f, 1.f } :
                         point4{ 1.f, .79f, .38f, 1.f };
    return segment{ head, tail, color, { type == kind::arrow ? 2.7f : 2.1f,
                                        static_cast<float>( type ), alpha, 0.f } };
}
} // namespace fp3d_projectile_fx
#endif
