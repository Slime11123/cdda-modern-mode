// Both the native vertex pass and the Iris conversion consume this same pose.
#ifdef FP3D_VRM_COMPUTE
ByteAddressBuffer pose_palette : register(t1, space0);
ByteAddressBuffer morph_deltas : register(t2, space0);
ByteAddressBuffer morph_weights : register(t3, space0);
#else
ByteAddressBuffer pose_palette : register(t2, space0);
ByteAddressBuffer morph_deltas : register(t3, space0);
ByteAddressBuffer morph_weights : register(t4, space0);
#endif

float3 rotate_vrm_yaw(float3 value, float2 heading) {
    return float3(heading.x * value.x - heading.y * value.z, value.y,
                  heading.y * value.x + heading.x * value.z);
}

void deform_with_joint(uint index, float weight, float4 position, float3 normal,
                       inout float3 skinned_position, inout float3 skinned_normal,
                       float3 tangent, inout float3 skinned_tangent) {
    if (weight <= 0.0)
        return;
    uint start = index * 96;
    const float4 row_x = asfloat(pose_palette.Load4(start));
    const float4 row_y = asfloat(pose_palette.Load4(start + 16));
    const float4 row_z = asfloat(pose_palette.Load4(start + 32));
    skinned_position += weight * float3(dot(row_x, position), dot(row_y, position), dot(row_z, position));
    skinned_tangent += weight * float3(dot(row_x.xyz, tangent), dot(row_y.xyz, tangent),
                                       dot(row_z.xyz, tangent));
    skinned_normal += weight * float3(dot(asfloat(pose_palette.Load3(start + 48)), normal),
                                      dot(asfloat(pose_palette.Load3(start + 64)), normal),
                                      dot(asfloat(pose_palette.Load3(start + 80)), normal));
}

void deform_vrm_vertex(uint2 morph_range, uint4 joints0, uint4 joints1,
                       float4 weights0, float4 weights1, inout float3 position,
                       inout float3 normal, inout float3 tangent) {
    for (uint entry = morph_range.x; entry < morph_range.y; ++entry) {
        uint delta = entry * 40;
        float weight = asfloat(morph_weights.Load(4 * morph_deltas.Load(delta)));
        if (weight != 0.0) {
            position += weight * asfloat(morph_deltas.Load3(delta + 4));
            normal += weight * asfloat(morph_deltas.Load3(delta + 16));
#ifdef FP3D_VRM_COMPUTE
            tangent += weight * asfloat(morph_deltas.Load3(delta + 28));
#endif
        }
    }
    float3 skinned_position = 0.0;
    float3 direction = 0.0;
    float3 tangent_direction = 0.0;
    float4 original = float4(position, 1.0);
    [unroll] for (uint i = 0; i < 4; ++i) {
        deform_with_joint(joints0[i], weights0[i], original, normal, skinned_position, direction,
                          tangent, tangent_direction);
        deform_with_joint(joints1[i], weights1[i], original, normal, skinned_position, direction,
                          tangent, tangent_direction);
    }
    float length_squared = dot(direction, direction);
    position = skinned_position;
    normal = length_squared > 1e-16 ? direction * rsqrt(length_squared) : float3(0, 1, 0);
    tangent = tangent_direction;
}
