// skin_vertex in, fp3d_geometry::vertex out. These are SDL GPU raw buffers.
ByteAddressBuffer input_vertices : register(t0, space0);
RWByteAddressBuffer native_vertices : register(u0, space1);
RWByteAddressBuffer native_tangents : register(u1, space1);
RWByteAddressBuffer native_lights : register(u2, space1);

cbuffer MaterialGeometry : register(b0, space2) {
    uint first_vertex;
    uint vertex_count;
    uint uv_set;
    uint use_vertex_color;
    float4 origin_and_uv_rotation;
    float4 uv_offset_scale;
    float4 material_color;
    float4 body_heading;
    uint4 light_and_instance;
};

uint4 joint_indices(uint2 packed) {
    return uint4(packed.x & 65535, packed.x >> 16, packed.y & 65535, packed.y >> 16);
}

float3 to_iris_tint(float3 linear_color) {
    linear_color = saturate(linear_color);
    return lerp(12.92 * linear_color, 1.055 * pow(linear_color, 1.0 / 2.4) - 0.055,
                step(0.0031308, linear_color));
}

[numthreads(64, 1, 1)]
void main(uint3 thread : SV_DispatchThreadID) {
    if (thread.x >= vertex_count)
        return;
    uint index = first_vertex + thread.x;
    uint source = index * 172;
    uint destination = index * 48;
    float3 position = asfloat(input_vertices.Load3(source));
    float3 normal = asfloat(input_vertices.Load3(source + 12));
    float4 color = use_vertex_color ? asfloat(input_vertices.Load4(source + 24)) : 1.0;
    float4 uv01 = asfloat(input_vertices.Load4(source + 40));
    float4 uv23 = asfloat(input_vertices.Load4(source + 56));
    uint4 joints0 = joint_indices(input_vertices.Load2(source + 72));
    uint4 joints1 = joint_indices(input_vertices.Load2(source + 80));
    float4 weights0 = asfloat(input_vertices.Load4(source + 88));
    float4 weights1 = asfloat(input_vertices.Load4(source + 104));
    uint2 morph_range = input_vertices.Load2(source + 120);
    float4 tangent_input = asfloat(input_vertices.Load4(source + 128));
    float3 tangent = tangent_input.xyz;
    uint skin_mode = input_vertices.Load(source + 144);
    float3 sdef_center = asfloat(input_vertices.Load3(source + 148));
    float3 sdef_delta = asfloat(input_vertices.Load3(source + 160));
    deform_vrm_vertex(morph_range, joints0, joints1, weights0, weights1, position, normal, tangent,
                      uv01, uv23, skin_mode, sdef_center, sdef_delta);
    apply_soft_pose(skin_mode, position, normal);
    float2 uv = uv_set == 0 ? uv01.xy : uv_set == 1 ? uv01.zw : uv_set == 2 ? uv23.xy : uv23.zw;
    position = rotate_vrm_yaw(position, body_heading.xy) * body_heading.z + origin_and_uv_rotation.xyz;
    normal = rotate_vrm_yaw(normal, body_heading.xy);
    float s, c;
    sincos(origin_and_uv_rotation.w, s, c);
    uv *= uv_offset_scale.zw;
    uv = float2(c * uv.x - s * uv.y, s * uv.x + c * uv.y) + uv_offset_scale.xy;
    native_vertices.Store3(destination, asuint(position));
    native_vertices.Store3(destination + 12, asuint(normal));
    native_vertices.Store2(destination + 24, asuint(uv));
    color *= material_color;
    native_vertices.Store4(destination + 32, asuint(float4(to_iris_tint(color.rgb), color.a)));
    tangent = rotate_vrm_yaw(tangent, body_heading.xy);
    tangent -= normal * dot(normal, tangent);
    const float tangent_len2 = dot(tangent, tangent);
    const float3 reference = abs(normal.y) < .9 ? float3(0, 1, 0) : float3(0, 0, 1);
    tangent = tangent_len2 > 1e-16 ? tangent * rsqrt(tangent_len2) : normalize(cross(reference, normal));
    const float handedness = tangent_input.w < 0.0 ? -1.0 : 1.0;
    const float sx = uv_offset_scale.z < 0.0 ? -1.0 : 1.0;
    const float sy = uv_offset_scale.w < 0.0 ? -1.0 : 1.0;
    tangent = normalize(c * sx * tangent / max(abs(uv_offset_scale.z), 1e-8) -
                        s * sy * handedness * cross(tangent, normal) / max(abs(uv_offset_scale.w), 1e-8));
    const uint3 encoded = asuint((int3)round(tangent * 127)) & 255;
    const uint sign_byte = sx * sy * handedness < 0.0 ? 129u : 127u;
    native_tangents.Store(index * 4, encoded.x | (encoded.y << 8) | (encoded.z << 16) | (sign_byte << 24));
    if (thread.x == 0) {
        const bool vertical_profile = (light_and_instance.x & 0x20000000u) != 0u;
        const uint base_y = vertical_profile ? asuint(origin_and_uv_rotation.y) : 0u;
        native_lights.Store2(light_and_instance.y * 8, uint2(light_and_instance.x, base_y));
    }
}
