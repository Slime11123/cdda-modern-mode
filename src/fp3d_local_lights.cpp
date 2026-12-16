#include "fp3d_local_lights.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace fp3d_local_lights
{
namespace
{
struct ranked_light {
    float score = 0.0f;
    selected value;
    std::size_t order;
};

bool contains( const std::string &id, const char *word )
{
    return id.find( word ) != std::string::npos;
}

} // namespace

std::vector<selected> select( const fp3d_snapshot::scene_snapshot &scene,
                              fp3d_camera::offset camera )
{
    return select( scene, camera, max_active );
}

std::vector<selected> select( const fp3d_snapshot::scene_snapshot &scene,
                              fp3d_camera::offset camera, std::size_t budget )
{
    if( budget == 0 ) {
        return {};
    }
    std::vector<ranked_light> ranked;
    ranked.reserve( std::min( budget, scene.lights.size() ) );
    // Worst retained light at the root. Equal scores keep capture order
    // so a larger candidate list cannot reshuffle equally bright fixtures.
    const auto better = []( const ranked_light &a, const ranked_light &b ) {
        return a.score != b.score ? a.score > b.score : a.order < b.order;
    };
    for( std::size_t i = 0; i < scene.lights.size(); ++i ) {
        const auto &source = scene.lights[i];
        if( !std::isfinite( source.intensity ) || source.intensity <= 0.0f ) {
            continue;
        }
        const auto rel = source.position - scene.origin;
        // Classic held beams follow the interpolated camera. Live emitters
        // stay on the carrier even when the camera orbits or zooms out.
        const bool held_beam = source.kind == fp3d_snapshot::light_kind::beam &&
                               ( contains( source.source, "native:flashlight_active_light" ) ||
                                 contains( source.source, "native:phone_active_light" ) );
        const bool follow_camera = held_beam && !source.realtime_offset;
        const auto offset = source.realtime_offset.value_or( std::array<float, 2>{} );
        const float x = follow_camera ? camera.x : rel.x() + offset[0];
        const float z = follow_camera ? camera.y : rel.y() + offset[1];
        const float y = follow_camera ? camera.height - 0.18f :
                        static_cast<float>( rel.z() ) * fp3d_camera::floor_height +
                        source.elevation;
        const float dx = x - camera.x;
        const float dz = z - camera.y;
        const float dy = y - camera.height;
        const float squared = held_beam ? 0.f : dx * dx + dy * dy + dz * dz;
        const float power = std::sqrt( source.intensity );
        const float radius = source.kind == fp3d_snapshot::light_kind::beam ?
                             std::clamp( 9.0f + power, 11.0f, 24.0f ) :
                             std::clamp( 5.0f + power * 1.4f, 6.0f, 21.0f );
        if( !std::isfinite( squared ) || squared > ( radius + 5.f ) * ( radius + 5.f ) ) {
            continue;
        }
        const float strength = std::clamp( .20f + power * .13f, .28f, 1.45f );
        const float score = strength * radius / ( 3.0f + std::sqrt( squared ) );
        if( ranked.size() == budget ) {
            if( score <= ranked.front().score ) {
                continue;
            }
            std::pop_heap( ranked.begin(), ranked.end(), better );
            ranked.pop_back();
        }
        selected light;
        light.position = { x, y, z, radius };
        const bool cold = contains( source.source, "phone" ) ||
                          contains( source.source, "flashlight" ) ||
                          contains( source.source, "led" ) ||
                          contains( source.source, "fluor" ) ||
                          contains( source.source, "arc" );
        const bool fire = source.kind == fp3d_snapshot::light_kind::flame ||
                          contains( source.source, "fire" ) ||
                          contains( source.source, "torch" );
        light.color = fire ? std::array<float,4>{ 1.0f,.56f,.28f,strength } :
                      cold ? std::array<float,4>{ .77f,.87f,1.0f,strength } :
                             std::array<float,4>{ 1.0f,.81f,.57f,strength };
        light.beam = source.kind == fp3d_snapshot::light_kind::beam ? 1.0f : 0.0f;
        light.held_beam = held_beam;
        light.fixture = source.kind == fp3d_snapshot::light_kind::fixture;
        ranked.push_back( { score, light, i } );
        std::push_heap( ranked.begin(), ranked.end(), better );
    }
    std::sort_heap( ranked.begin(), ranked.end(), better );
    std::vector<selected> chosen;
    const auto n = std::min( ranked.size(), budget );
    chosen.reserve( n );
    for( std::size_t i = 0; i < n; ++i ) {
        chosen.push_back( ranked[i].value );
    }
    return chosen;
}

} // namespace fp3d_local_lights
#endif
