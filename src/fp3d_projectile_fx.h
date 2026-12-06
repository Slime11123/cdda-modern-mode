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
    point4 shape; // Half-width in pixels, shape index, opacity, reserved.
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

inline unsigned duration( kind type, std::size_t steps )
{
    return type == kind::bullet ? 90 + 4 * std::min<std::size_t>( steps, 25 ) :
           145 + 12 * std::min<std::size_t>( steps, 19 );
}

inline std::optional<segment> sample( const std::vector<position> &path,
                                      const fp3d_gpu_camera_math::matrix4 &camera,
                                      kind type, std::uint64_t elapsed )
{
    if( path.size() < 2 ) {
        return std::nullopt;
    }
    const auto lifetime = duration( type, path.size() - 1 );
    if( elapsed >= lifetime ) {
        return std::nullopt;
    }
    const float time = elapsed / static_cast<float>( lifetime );
    const float head_t = std::min( 1.f, .12f + time );
    const float tail_tiles = type == kind::bullet ? 2.2f : type == kind::arrow ? .85f : .48f;
    const float tail_t = std::max( .025f, head_t - tail_tiles / ( path.size() - 1 ) );
    const auto a = sample_path( path, head_t );
    const auto b = sample_path( path, tail_t );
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
