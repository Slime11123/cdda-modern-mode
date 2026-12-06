#pragma once
#ifndef CATA_SRC_FP3D_VRM_MATERIAL_GPU_H
#define CATA_SRC_FP3D_VRM_MATERIAL_GPU_H

#include "fp3d_gpu_textured.h"
#include "fp3d_vrm_data.h"
#include "fp3d_vrm_skinning.h"

namespace fp3d_vrm
{
enum texture_slot : unsigned {
    base_slot, normal_slot, shade_slot, shift_slot, emission_slot, matcap_slot,
    rim_slot, animation_slot, width_slot, texture_slot_count
};

struct texture_transform_uniforms {
    vec4 offset_scale{ 0.f, 0.f, 1.f, 1.f };
    vec4 rotation_coord_strength_enabled{};
};

// Layout shared by both stages of fp3d_vrm_material.hlsl.
struct material_uniforms {
    vec4 base;
    vec4 shade_shift;
    vec4 emission_toony;
    vec4 matcap_gi;
    vec4 rim_mix;
    vec4 rim_power_lift_cutoff_alpha;
    vec4 outline_color_mix;
    vec4 outline_mode_width_distance_pass;
    vec4 uv_scroll_rotation_time;
    vec4 flags;
    vec4 display{ 1.f, 1.f, 0.f, 0.f };
    vec4 base_add{};
    vec4 pmx_sphere_multiply{ 1.f, 1.f, 1.f, 1.f };
    vec4 pmx_sphere_add{};
    vec4 pmx_toon_multiply{ 1.f, 1.f, 1.f, 1.f };
    vec4 pmx_toon_add{};
    std::array<texture_transform_uniforms, texture_slot_count> texture_transform;
};

static_assert( uv_sets == 4 && sizeof( material_uniforms ) == 34 * sizeof( vec4 ) );

struct gpu_material {
    material_uniforms uniforms{};
    std::array<std::optional<std::uint32_t>, texture_slot_count> textures;
};

inline gpu_material make_gpu_material( const material &value )
{
    gpu_material result;
    auto &uniforms = result.uniforms;
    const auto pack = []( const vec3 &color, float scalar ) {
        return vec4{ color[0], color[1], color[2], scalar };
    };
    const auto set_texture = [&]( const texture_slot slot, const texture_binding &texture ) {
        result.textures[slot] = texture.texture;
        uniforms.texture_transform[slot] = {
            { texture.offset[0], texture.offset[1], texture.scale[0], texture.scale[1] },
            { texture.rotation, static_cast<float>( texture.tex_coord ),
              texture.texture ? texture.strength : 0.f, texture.texture ? 1.f : 0.f }
        };
    };
    uniforms.base = value.base_color;
    uniforms.rim_power_lift_cutoff_alpha[2] = value.alpha_cutoff;
    uniforms.rim_power_lift_cutoff_alpha[3] = static_cast<float>( value.alpha );
    uniforms.emission_toony = pack( value.emissive, 0.f );
    for( unsigned i = 0; i < value.emissive.size(); ++i ) {
        uniforms.emission_toony[i] *= value.emissive_strength;
    }
    uniforms.flags[1] = value.unlit;
    set_texture( base_slot, value.base );
    set_texture( normal_slot, value.normal );
    set_texture( emission_slot, value.emission );
    if( value.toon ) {
        const auto &toon = *value.toon;
        uniforms.flags[0] = value.pmx ? 2.f + value.sphere_mode : 1.f;
        uniforms.shade_shift = pack( toon.shade_color, toon.shading_shift );
        uniforms.emission_toony[3] = toon.shading_toony;
        uniforms.matcap_gi = pack( toon.matcap_factor, toon.gi_equalization );
        uniforms.rim_mix = pack( toon.rim_color, toon.rim_lighting_mix );
        uniforms.rim_power_lift_cutoff_alpha[0] = toon.rim_fresnel_power;
        uniforms.rim_power_lift_cutoff_alpha[1] = toon.rim_lift;
        uniforms.outline_color_mix = pack( toon.outline_color, toon.outline_lighting_mix );
        uniforms.outline_mode_width_distance_pass = { static_cast<float>( toon.outline ),
                toon.outline_width, toon.legacy_outline_distance.value_or( 0.f ), 0.f };
        uniforms.uv_scroll_rotation_time = { toon.uv_scroll[0], toon.uv_scroll[1], toon.uv_rotation, 0.f };
        set_texture( shade_slot, toon.shade_texture );
        set_texture( shift_slot, toon.shading_shift_texture );
        set_texture( matcap_slot, toon.matcap_texture );
        set_texture( rim_slot, toon.rim_texture );
        set_texture( animation_slot, toon.uv_animation_mask );
        set_texture( width_slot, toon.outline_width_texture );
    }
    return result;
}

inline SDL_GPUVertexInputState vrm_vertex_input()
{
    static constexpr SDL_GPUVertexBufferDescription buffers[] = {
        { 0, sizeof( skin_vertex ), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 },
        { 1, sizeof( fp3d_gpu::mesh_instance ), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0 }
    };
    static constexpr SDL_GPUVertexAttribute attributes[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof( skin_vertex, position ) },
        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof( skin_vertex, uv ) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof( skin_vertex, color ) },
        { 3, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof( fp3d_gpu::mesh_instance, offset ) },
        { 4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof( skin_vertex, uv ) + sizeof( vec4 ) },
        { 5, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof( skin_vertex, normal ) },
        { 6, 0, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4, offsetof( skin_vertex, joints ) },
        { 7, 0, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4, offsetof( skin_vertex, joints ) + 4 * sizeof( std::uint16_t ) },
        { 8, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof( skin_vertex, weights ) },
        { 9, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof( skin_vertex, weights ) + sizeof( vec4 ) },
        { 10, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT2, offsetof( skin_vertex, morph_range ) },
        { 11, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT, offsetof( skin_vertex, pmx_skin_mode ) },
        { 12, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof( skin_vertex, sdef_center ) },
        { 13, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof( skin_vertex, sdef_half_delta ) }
    };
    return { buffers, std::size( buffers ), attributes, std::size( attributes ) };
}
} // namespace fp3d_vrm

#endif // CATA_SRC_FP3D_VRM_MATERIAL_GPU_H
