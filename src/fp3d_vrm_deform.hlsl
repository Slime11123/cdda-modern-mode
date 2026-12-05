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

float4 quaternion_product(float4 a, float4 b) {
    return float4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz));
}

float3 quaternion_rotate(float4 q, float3 value) {
    float3 t = 2.0 * cross(q.xyz, value);
    return value + q.w * t + cross(q.xyz, t);
}

float4 joint_rotation(uint index, out float3 translation) {
    uint start = index * 96;
    float4 a = asfloat(pose_palette.Load4(start));
    float4 b = asfloat(pose_palette.Load4(start + 16));
    float4 c = asfloat(pose_palette.Load4(start + 32));
    translation = float3(a.w, b.w, c.w);
    float trace = a.x + b.y + c.z;
    float s;
    float4 q;
    if (trace > 0.0) {
        s = 2.0 * sqrt(1.0 + trace);
        q = float4((c.y - b.z) / s, (a.z - c.x) / s, (b.x - a.y) / s, 0.25 * s);
    } else if (a.x >= b.y && a.x >= c.z) {
        s = 2.0 * sqrt(1.0 + a.x - b.y - c.z);
        q = float4(0.25 * s, (a.y + b.x) / s, (a.z + c.x) / s, (c.y - b.z) / s);
    } else if (b.y >= c.z) {
        s = 2.0 * sqrt(1.0 + b.y - a.x - c.z);
        q = float4((a.y + b.x) / s, 0.25 * s, (b.z + c.y) / s, (a.z - c.x) / s);
    } else {
        s = 2.0 * sqrt(1.0 + c.z - a.x - b.y);
        q = float4((a.z + c.x) / s, (b.z + c.y) / s, 0.25 * s, (b.x - a.y) / s);
    }
    return normalize(q);
}

float4 skin_rotation_mix(float4 a, float4 b, float t) {
    float cosine = dot(a, b);
    if (cosine < 0.0) {
        b = -b;
        cosine = -cosine;
    }
    if (cosine > 0.9995)
        return normalize(lerp(a, b, t));
    float angle = acos(clamp(cosine, 0.0, 1.0));
    return (sin((1.0 - t) * angle) * a + sin(t * angle) * b) / sin(angle);
}

void deform_sdef(uint2 joints, float weight, float3 center, float3 half_delta,
                 inout float3 position, inout float3 normal, inout float3 tangent) {
    float3 translate_a, translate_b;
    float4 a = joint_rotation(joints.x, translate_a);
    float4 b = joint_rotation(joints.y, translate_b);
    float4 rotation = skin_rotation_mix(b, a, weight);
    float3 anchor_a = quaternion_rotate(a, center + half_delta * (1.0 - weight)) + translate_a;
    float3 anchor_b = quaternion_rotate(b, center - half_delta * weight) + translate_b;
    position = quaternion_rotate(rotation, position - center) + lerp(anchor_b, anchor_a, weight);
    normal = quaternion_rotate(rotation, normal);
    tangent = quaternion_rotate(rotation, tangent);
}

bool deform_qdef(uint4 joints, float4 weights,
                 inout float3 position, inout float3 normal, inout float3 tangent) {
    float4 real_part = 0.0;
    float4 dual_part = 0.0;
    float4 pivot = 0.0;
    bool oriented = false;
    [unroll] for (uint i = 0; i < 4; ++i) {
        float weight = weights[i];
        if (weight <= 0.0)
            continue;
        float3 translation;
        float4 rotation = joint_rotation(joints[i], translation);
        if (!oriented) {
            pivot = rotation;
            oriented = true;
        }
        weight = dot(pivot, rotation) < 0.0 ? -weight : weight;
        real_part += rotation * weight;
        dual_part += quaternion_product(float4(translation, 0.0), rotation) * (0.5 * weight);
    }
    float norm = dot(real_part, real_part);
    if (norm <= 1e-16)
        return false;
    float inverse_length = rsqrt(norm);
    float4 rotation = real_part * inverse_length;
    float4 dual = dual_part * inverse_length;
    dual -= rotation * dot(rotation, dual);
    float3 translation = 2.0 * quaternion_product(dual, float4(-rotation.xyz, rotation.w)).xyz;
    position = quaternion_rotate(rotation, position) + translation;
    normal = quaternion_rotate(rotation, normal);
    tangent = quaternion_rotate(rotation, tangent);
    return true;
}

void deform_vrm_vertex(uint2 morph_range, uint4 joints0, uint4 joints1,
                       float4 weights0, float4 weights1, inout float3 position,
                       inout float3 normal, inout float3 tangent,
                       inout float4 uv01, inout float4 uv23,
                       uint skin_mode, float3 sdef_center, float3 sdef_delta) {
    for (uint entry = morph_range.x; entry < morph_range.y; ++entry) {
        uint delta = entry * 52;
        float weight = asfloat(morph_weights.Load(4 * morph_deltas.Load(delta)));
        if (weight != 0.0) {
            position += weight * asfloat(morph_deltas.Load3(delta + 4));
            normal += weight * asfloat(morph_deltas.Load3(delta + 16));
#ifdef FP3D_VRM_COMPUTE
            tangent += weight * asfloat(morph_deltas.Load3(delta + 28));
#endif
            float2 uv = weight * asfloat(morph_deltas.Load2(delta + 40));
            uint channel = morph_deltas.Load(delta + 48);
            if (channel == 0) uv01.xy += uv;
            if (channel == 1) uv01.zw += uv;
            if (channel == 2) uv23.xy += uv;
            if (channel == 3) uv23.zw += uv;
        }
    }
    skin_mode &= 3;
    if (skin_mode == 1) {
        deform_sdef(joints0.xy, saturate(weights0.x), sdef_center, sdef_delta, position, normal, tangent);
        return;
    }
    // HLSL shader model 5 evaluates both operands of &&. QDEF changes the
    // input pose, so invoking it for linear vertices would skin them twice.
    if (skin_mode == 2) {
        if (deform_qdef(joints0, weights0, position, normal, tangent))
            return;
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

void apply_soft_pose(uint skin_flags, inout float3 position, inout float3 normal) {
    uint slot = skin_flags >> 2;
    if (slot != 0) {
        uint address = slot * 4;
        if (morph_weights.Load(address) != 0) {
            position = asfloat(morph_weights.Load3(address + 4));
            float3 simulated_normal = asfloat(morph_weights.Load3(address + 16));
            float length_squared = dot(simulated_normal, simulated_normal);
            if (length_squared > 1e-12) {
                simulated_normal *= rsqrt(length_squared);
                normal = dot(normal, simulated_normal) >= 0 ? simulated_normal : -simulated_normal;
            }
        }
    }
}
