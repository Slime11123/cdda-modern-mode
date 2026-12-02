#include "fp3d_vrm_pose.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "fp3d_vrm_rotation.h"

namespace fp3d_vrm
{

matrix4 multiply( const matrix4 &a, const matrix4 &b )
{
    matrix4 result{};
    for( std::size_t col = 0; col < 4; ++col ) {
        for( std::size_t row = 0; row < 4; ++row ) {
            for( std::size_t k = 0; k < 4; ++k ) {
                result[col * 4 + row] += a[k * 4 + row] * b[col * 4 + k];
            }
        }
    }
    return result;
}

matrix4 local_matrix( const node_transform &pose )
{
    const auto [x, y, z, w] = pose.rotation;
    const auto [sx, sy, sz] = pose.scale;
    const auto [tx, ty, tz] = pose.translation;
    return { sx * ( 1 - 2 * ( y * y + z * z ) ), sx * 2 * ( x * y + z * w ), sx * 2 * ( x * z - y * w ), 0,
             sy * 2 * ( x * y - z * w ), sy * ( 1 - 2 * ( x * x + z * z ) ), sy * 2 * ( y * z + x * w ), 0,
             sz * 2 * ( x * z + y * w ), sz * 2 * ( y * z - x * w ), sz * ( 1 - 2 * ( x * x + y * y ) ), 0,
             tx, ty, tz, 1 };
}

std::optional<node_transform> decompose_local_matrix( const matrix4 &matrix )
{
    if( std::abs( matrix[3] ) > 1e-6f || std::abs( matrix[7] ) > 1e-6f ||
        std::abs( matrix[11] ) > 1e-6f || std::abs( matrix[15] - 1.f ) > 1e-6f ) {
        return std::nullopt;
    }
    node_transform result;
    result.translation = { matrix[12], matrix[13], matrix[14] };
    std::array<vec3, 3> axes;
    for( unsigned i = 0; i < axes.size(); ++i ) {
        const vec3 axis{ matrix[4 * i], matrix[4 * i + 1], matrix[4 * i + 2] };
        result.scale[i] = std::hypot( axis[0], axis[1], axis[2] );
        if( result.scale[i] < 1e-8f || !std::isfinite( result.scale[i] ) ) {
            return std::nullopt;
        }
        axes[i] = { axis[0] / result.scale[i], axis[1] / result.scale[i], axis[2] / result.scale[i] };
    }
    for( unsigned i = 0; i < axes.size(); ++i ) {
        if( std::abs( std::inner_product( axes[i].begin(), axes[i].end(), axes[( i + 1 ) % 3].begin(), 0.f ) ) > .0003f ) {
            return std::nullopt;
        }
    }
    const auto &[ax, ay, az] = axes[0];
    const auto &[bx, by, bz] = axes[1];
    const auto &[cx, cy, cz] = axes[2];
    if( ax * ( by * cz - bz * cy ) + ay * ( bz * cx - bx * cz ) + az * ( bx * cy - by * cx ) < 0.f ) {
        result.scale[0] = -result.scale[0];
        for( auto &part : axes[0] ) {
            part = -part;
        }
    }
    const float trace = ax + by + cz;
    vec4 direction;
    if( trace > 0.f ) {
        const float s = 2.f * std::sqrt( 1.f + trace );
        direction = { ( bz - cy ) / s, ( cx - az ) / s, ( ay - bx ) / s, s * .25f };
    } else if( ax >= by && ax >= cz ) {
        const float s = 2.f * std::sqrt( 1.f + ax - by - cz );
        direction = { s * .25f, ( bx + ay ) / s, ( cx + az ) / s, ( bz - cy ) / s };
    } else if( by >= cz ) {
        const float s = 2.f * std::sqrt( 1.f + by - ax - cz );
        direction = { ( bx + ay ) / s, s * .25f, ( cy + bz ) / s, ( cx - az ) / s };
    } else {
        const float s = 2.f * std::sqrt( 1.f + cz - ax - by );
        direction = { ( cx + az ) / s, ( cy + bz ) / s, s * .25f, ( ay - bx ) / s };
    }
    result.rotation = normalized_rotation( direction );
    return result;
}

std::vector<node_transform> rest_pose( const model &resource )
{
    std::vector<node_transform> result;
    result.reserve( resource.nodes.size() );
    for( const auto &node : resource.nodes ) {
        result.push_back( node.rest_transform );
    }
    return result;
}

std::vector<matrix4> world_matrices( const model &resource, const std::vector<node_transform> *pose )
{
    std::vector<matrix4> result( resource.nodes.size() );
    node_transform orientation;
    orientation.rotation = resource.orientation_to_vrm1;
    const auto conversion = local_matrix( orientation );
    for( const auto node : resource.node_order ) {
        const auto &description = resource.nodes[node];
        const auto &transform = pose ? pose->at( node ) : description.rest_transform;
        const auto local = description.matrix.value_or( local_matrix( transform ) );
        const auto &parent = description.parent ? result[*description.parent] : conversion;
        auto &world = result[node];
        world = multiply( parent, local );
        if( !std::all_of( world.begin(), world.end(), []( const float value ) {
        return std::isfinite( value ) && std::abs( value ) <= 1000000.f;
    } ) ) {
            throw std::runtime_error( "VRM hierarchy produces an unusable transform" );
        }
    }
    return result;
}

vec3 transform_point( const matrix4 &matrix, const vec3 &position )
{
    return { matrix[0] * position[0] + matrix[4] * position[1] + matrix[8] * position[2] + matrix[12],
             matrix[1] * position[0] + matrix[5] * position[1] + matrix[9] * position[2] + matrix[13],
             matrix[2] * position[0] + matrix[6] * position[1] + matrix[10] * position[2] + matrix[14] };
}

vec3 unit_vector( const vec3 &vector )
{
    const float length = std::hypot( vector[0], vector[1], vector[2] );
    if( !( length > 1e-8f ) || !std::isfinite( length ) ) {
        return { 0, 1, 0 };
    }
    return { vector[0] / length, vector[1] / length, vector[2] / length };
}

matrix4 normal_matrix( const matrix4 &matrix )
{
    const float a = matrix[0], b = matrix[4], c = matrix[8];
    const float d = matrix[1], e = matrix[5], f = matrix[9];
    const float g = matrix[2], h = matrix[6], i = matrix[10];
    const float xy = f * g - d * i;
    const float xx = e * i - f * h;
    const float xz = d * h - e * g;
    const float determinant = a * xx + b * xy + c * xz;
    if( std::abs( determinant ) < 1e-12f ) {
        return identity_matrix;
    }
    return { xx / determinant, ( c * h - b * i ) / determinant, ( b * f - c * e ) / determinant, 0.f,
             xy / determinant, ( a * i - c * g ) / determinant, ( c * d - a * f ) / determinant, 0.f,
             xz / determinant, ( b * g - a * h ) / determinant, ( a * e - b * d ) / determinant, 0.f,
             0.f, 0.f, 0.f, 1.f };
}

vec3 transform_normal( const matrix4 &matrix, const vec3 &normal )
{
    return unit_vector( transform_point( normal_matrix( matrix ), normal ) );
}

} // namespace fp3d_vrm
