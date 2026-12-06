#pragma once
#ifndef CATA_SRC_FP3D_CAMERA_COVERAGE_H
#define CATA_SRC_FP3D_CAMERA_COVERAGE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "fp3d_gpu_camera_math.h"

namespace fp3d_gpu
{
// Conservative CPU occlusion for the camera pass. Each entry records a far
// depth only when a single known opaque face covers the ENTIRE screen bin.
// Thin gaps, near-plane clipping, and unproven coverage keep the draw.
class camera_coverage
{
    public:
        using point = std::array<float, 3>;
        camera_coverage( fp3d_gpu_camera_math::matrix4 camera, float near_clip, float far_clip ) :
            camera_( camera ), near_( near_clip ), far_( far_clip ) {
            far_depth_.fill( std::numeric_limits<float>::infinity() );
        }

        bool add( const std::array<point, 4> &face ) {
            std::array<point, 4> screen{};
            float farthest = 0.f;
            for( size_t i = 0; i < face.size(); ++i ) {
                if( !project( face[i], screen[i] ) ) {
                    return false;
                }
                farthest = std::max( farthest, screen[i][2] );
            }
            struct edge { float a; float b; float c; };
            std::array<edge, 4> edges{};
            const float area = ( screen[1][0] - screen[0][0] ) * ( screen[2][1] - screen[0][1] ) -
                               ( screen[1][1] - screen[0][1] ) * ( screen[2][0] - screen[0][0] );
            if( std::abs( area ) < .02f ) {
                return false;
            }
            const float direction = area > 0.f ? 1.f : -1.f;
            for( size_t i = 0; i < screen.size(); ++i ) {
                const auto &a = screen[i];
                const auto &b = screen[( i + 1 ) % screen.size()];
                auto &e = edges[i];
                e.a = ( a[1] - b[1] ) * direction;
                e.b = ( b[0] - a[0] ) * direction;
                e.c = -( e.a * a[0] + e.b * a[1] );
            }
            auto [x0, x1, y0, y1] = screen_bounds( screen );
            bool covered = false;
            for( int y = low( y0, height ); y < high( y1, height ); ++y ) {
                for( int x = low( x0, width ); x < high( x1, width ); ++x ) {
                    if( std::all_of( edges.begin(), edges.end(), [&]( const edge &e ) {
                    const float outside_x = static_cast<float>( x ) + ( e.a < 0.f ? 1.01f : -.01f );
                    const float outside_y = static_cast<float>( y ) + ( e.b < 0.f ? 1.01f : -.01f );
                    return e.a * outside_x + e.b * outside_y + e.c > .001f;
                    } ) ) {
                        auto &depth = far_depth_[y * width + x];
                        depth = std::min( depth, farthest );
                        covered = true;
                    }
                }
            }
            return covered;
        }

        bool hides( const point &min, const point &max, bool require_interior = false ) const {
            std::array<point, 8> screen{};
            float nearest = far_;
            for( unsigned i = 0; i < screen.size(); ++i ) {
                if( !project( { i & 1 ? max[0] : min[0], i & 2 ? max[1] : min[1],
                               i & 4 ? max[2] : min[2] }, screen[i] ) ) {
                    return false;
                }
                nearest = std::min( nearest, screen[i][2] );
            }
            auto [x0, x1, y0, y1] = screen_bounds( screen );
            // A pack can translate/scale clip coordinates for temporal AA.
            // Do not base its proof on clipping off portions of this box.
            if( require_interior && ( x0 < .1f || y0 < .1f || x1 > width - .1f || y1 > height - .1f ) ) {
                return false;
            }
            const int left = low( x0 - .01f, width );
            const int right = high( x1 + .01f, width );
            const int top = low( y0 - .01f, height );
            const int bottom = high( y1 + .01f, height );
            if( left >= right || top >= bottom ) {
                return false;
            }
            for( int y = top; y < bottom; ++y ) {
                for( int x = left; x < right; ++x ) {
                    if( !( far_depth_[y * width + x] + .075f < nearest ) ) {
                        return false;
                    }
                }
            }
            return true;
        }

    private:
        static constexpr int width = 64;
        static constexpr int height = 48;
        static int low( float v, int limit ) {
            return static_cast<int>( std::floor( std::clamp( v, 0.f, static_cast<float>( limit ) ) ) );
        }
        static int high( float v, int limit ) {
            return static_cast<int>( std::ceil( std::clamp( v, 0.f, static_cast<float>( limit ) ) ) );
        }
        bool project( const point &in, point &out ) const {
            const auto p = camera_.transform( in[0], in[1], in[2] );
            if( !( p[3] > near_ + .025f && p[3] < far_ - .025f ) ) {
                return false;
            }
            out = { ( p[0] / p[3] + 1.f ) * ( width / 2.f ),
                    ( p[1] / p[3] + 1.f ) * ( height / 2.f ), p[3] };
            return std::isfinite( out[0] ) && std::isfinite( out[1] );
        }
        template<size_t N>
        static std::array<float, 4> screen_bounds( const std::array<point, N> &corners ) {
            std::array<float, 4> bounds{ corners[0][0], corners[0][0], corners[0][1], corners[0][1] };
            for( const auto &p : corners ) {
                bounds[0] = std::min( bounds[0], p[0] );
                bounds[1] = std::max( bounds[1], p[0] );
                bounds[2] = std::min( bounds[2], p[1] );
                bounds[3] = std::max( bounds[3], p[1] );
            }
            return bounds;
        }

        fp3d_gpu_camera_math::matrix4 camera_;
        float near_;
        float far_;
        std::array<float, width * height> far_depth_{};
};
} // namespace fp3d_gpu
#endif // CATA_SRC_FP3D_CAMERA_COVERAGE_H
