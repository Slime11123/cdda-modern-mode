// Shared native and VRM fragment lighting.
R"hlsl(
Texture2D<float> beam_depth : register(t1, space2);
SamplerState beam_sampler : register(s1, space2);
Texture2D<float> sun_depth : register(t2, space2);
SamplerState sun_sampler : register(s2, space2);
Texture2D<float> far_sun_depth : register(t3, space2);
SamplerState far_sun_sampler : register(s3, space2);
Texture2D<float> point_depth : register(t4, space2);
SamplerState point_sampler : register(s4, space2);
cbuffer Atmosphere : register(b0, space3) {
    float4 fog_color_start;
    float4 fog_inverse_range_and_padding;
    float4 local_eye_and_count;
    float4 local_forward_and_daylight;
    float4 local_position[8];
    float4 local_energy[8];
    float4 local_beam_flags[2];
    row_major float4x4 beam_clip_from_world;
    float4 beam_index_and_texel;
    row_major float4x4 sun_clip_from_world;
    row_major float4x4 far_sun_clip_from_world;
    float4 sun_direction_strength;
    float4 sun_texel_sizes;
    float4 point_index_and_texel;
    float4 pbr_eye_strength;
    float4 pbr_sun_daylight;
};

float depth_visibility(Texture2D<float> map, SamplerState map_sampler, float2 uv,
                       float depth, float bias, float texel) {
    float visibility = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float blocker = map.SampleLevel(map_sampler, uv + float2(x, y) * texel, 0);
            visibility += step(depth - bias, blocker);
        }
    }
    return visibility / 9.0;
}

float beam_visibility(float3 world) {
    float4 clip = mul(beam_clip_from_world, float4(world, 1.0));
    if (clip.w <= 0.05)
        return 1.0;
    float3 ndc = clip.xyz / clip.w;
    float2 uv = ndc.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0))
        return 0.0;
    float bias = 0.00008 + 0.0015 / max(1.0, clip.w * clip.w);
    return depth_visibility(beam_depth, beam_sampler, uv, ndc.z, bias, beam_index_and_texel.y);
}

// Correct the comparison depth at each texel centre on the receiver plane.
// The two orthographic sun rows point right/up; texture v points down.
// The translation drops out, so moving the object through a texel does not
// alternately classify adjacent samples of its own plane as blockers.
float2 sun_depth_step(float4x4 light, float3 n, float facing, float texel) {
    float3 right = light[0].xyz;
    float3 up = light[1].xyz;
    float scale = 2.0 * texel * length(light[2].xyz) / max(facing, 0.03);
    return scale * float2(dot(n, right) / max(dot(right, right), 1e-10),
                          -dot(n, up) / max(dot(up, up), 1e-10));
}

float native_sun_visibility(Texture2D<float> map, SamplerState map_sampler, float2 uv,
                            float depth, float texel, float2 dz) {
    float2 phase = frac(uv / texel) - 0.5;
    float visibility = 0.0;
    float total = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float2 offset = float2(x, y);
            float2 weights = max(0.0, 1.5 - abs(offset - phase));
            float weight = weights.x * weights.y;
            float blocker = map.SampleLevel(map_sampler, uv + offset * texel, 0);
            float receiver = depth + dot(dz, offset - phase);
            visibility += weight * step(receiver, blocker);
            total += weight;
        }
    }
    return visibility / total;
}

float sun_occlusion(float3 world, float3 normal) {
    float facing = saturate(dot(normal, sun_direction_strength.xyz));
    if (facing <= 0.03)
        return 0.0;
    float3 receiver = world + normal * (abs(normal.y) < 0.5 ? 0.055 : 0.014);
    float3 ndc = mul(sun_clip_from_world, float4(receiver, 1.0)).xyz;
    float2 uv = ndc.xy * float2(0.5, -0.5) + 0.5;
    float edge = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y));
    float bias = 0.00070 + 0.00135 * (1.0 - facing);
    float near_texel = sun_texel_sizes.x;
    float far_texel = sun_texel_sizes.y;
    float near_weight = far_texel > 0.0 ? smoothstep(0.075, 0.175, edge) :
                        smoothstep(2.0 * near_texel, 0.075, edge);
    if (ndc.z <= 0.0 || ndc.z >= 1.0)
        near_weight = 0.0;
    float occlusion = 0.0;
    if (near_weight > 0.001 && edge > 2.0 * near_texel) {
        float visibility = native_sun_visibility(sun_depth, sun_sampler, uv, ndc.z - bias,
            near_texel, sun_depth_step(sun_clip_from_world, normal, facing, near_texel));
        occlusion = (1.0 - visibility) * near_weight;
    }
    if (far_texel > 0.0 && near_weight < 0.999) {
        float3 far_ndc = mul(far_sun_clip_from_world, float4(receiver, 1.0)).xyz;
        float2 far_uv = far_ndc.xy * float2(0.5, -0.5) + 0.5;
        float far_edge = min(min(far_uv.x, far_uv.y), min(1.0 - far_uv.x, 1.0 - far_uv.y));
        if (far_edge > 2.0 * far_texel && far_ndc.z > 0.0 && far_ndc.z < 1.0) {
            float far_occlusion = 1.0 - native_sun_visibility(far_sun_depth, far_sun_sampler,
                far_uv, far_ndc.z - bias - 0.00035, far_texel,
                sun_depth_step(far_sun_clip_from_world, normal, facing, far_texel));
            occlusion += far_occlusion * (1.0 - near_weight) * smoothstep(0.015, 0.045, far_edge);
        }
    }
    return occlusion * smoothstep(0.03, 0.23, facing) * sun_direction_strength.w;
}

float point_depth_sample(float3 ray) {
    float3 extent = abs(ray);
    float2 uv;
    float face;
    if (extent.x >= max(extent.y, extent.z)) {
        face = ray.x >= 0.0 ? 0.0 : 1.0;
        uv = float2(ray.x >= 0.0 ? -ray.z : ray.z, -ray.y) / extent.x;
    } else if (extent.y >= extent.z) {
        face = ray.y >= 0.0 ? 2.0 : 3.0;
        uv = float2(ray.x, ray.y >= 0.0 ? ray.z : -ray.z) / extent.y;
    } else {
        face = ray.z >= 0.0 ? 4.0 : 5.0;
        uv = float2(ray.z >= 0.0 ? ray.x : -ray.x, -ray.y) / extent.z;
    }
    float inset = 0.5 * point_index_and_texel.y;
    uv = clamp(uv * 0.5 + 0.5, inset, 1.0 - inset);
    float row = floor(face / 3.0);
    return point_depth.SampleLevel(point_sampler,
        (uv + float2(face - row * 3.0, row)) / float2(3.0, 2.0), 0);
}

float point_visibility(float3 world, float4 light) {
    float3 ray = world - light.xyz;
    float3 extent = abs(ray);
    float distance = max(max(extent.x, extent.y), extent.z);
    const float near_plane = 0.05;
    if (distance <= near_plane)
        return 1.0;
    float depth = light.w / (light.w - near_plane) * (1.0 - near_plane / distance);
    float bias = 0.00015 + 0.0015 / max(1.0, distance * distance);
    float3 direction = normalize(ray);
    float3 axis = abs(direction.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 side = normalize(cross(direction, axis));
    float3 up = cross(direction, side);
    float spread = 2.0 * distance * point_index_and_texel.y;
    float visible = step(depth - bias, point_depth_sample(ray));
    visible += step(depth - bias, point_depth_sample(ray + side * spread));
    visible += step(depth - bias, point_depth_sample(ray - side * spread));
    visible += step(depth - bias, point_depth_sample(ray + up * spread));
    visible += step(depth - bias, point_depth_sample(ray - up * spread));
    return visible * 0.2;
}

float3 local_lighting(float3 world, float3 normal) {
    float normal_length = length(normal);
    float3 receiver = normal_length > 0.0000001 ? normal / normal_length : float3(0, 0, 0);
    if (dot(receiver, local_eye_and_count.xyz - world) < 0.0)
        receiver = -receiver;
    float3 illumination = float3(0, 0, 0);
    [loop] for (int i = 0; i < (int)local_eye_and_count.w; ++i) {
        float4 source = local_position[i];
        float4 energy = local_energy[i];
        float3 delta = source.xyz - world;
        float distance = length(delta);
        if (distance <= 0.001 || distance >= source.w)
            continue;
        float3 to_light = delta / distance;
        float attenuation = 1.0 - distance / source.w;
        float cone = local_beam_flags[i / 4][i % 4] > 0.5 ?
                     0.04 + 0.96 * smoothstep(0.67, 0.93, dot(-to_light, local_forward_and_daylight.xyz)) : 1.0;
        if (i + 1 == (int)beam_index_and_texel.x) {
            cone = smoothstep(0.67, 0.93, dot(-to_light, local_forward_and_daylight.xyz)) *
                   beam_visibility(world + receiver * 0.015);
        }
        if (i + 1 == (int)point_index_and_texel.x)
            cone *= point_visibility(world + receiver * 0.015, source);
        float front = normal_length > 0.0000001 ? smoothstep(-0.06, 0.23, dot(receiver, to_light)) : 0.48;
        illumination += energy.rgb * energy.w * attenuation * attenuation * cone * front;
    }
    return min(illumination * (1.0 - 0.22 * local_forward_and_daylight.w), 1.20);
}
)hlsl"
