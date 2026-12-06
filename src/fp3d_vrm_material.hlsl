struct TextureTransform {
    float4 offset_scale;
    float4 rotation_coord_strength_enabled;
};

static const int base_slot = 0;
static const int normal_slot = 1;
static const int shade_slot = 2;
static const int shift_slot = 3;
static const int emission_slot = 4;
static const int matcap_slot = 5;
static const int rim_slot = 6;
static const int animation_slot = 7;
static const int width_slot = 8;

#ifdef FP3D_VRM_VERTEX
cbuffer Camera : register(b0, space1) {
    row_major float4x4 clip_from_world;
    float4 light_direction_ambient;
    float4 direct_and_translation;
};
Texture2D<float4> outline_width_image : register(t0, space0);
SamplerState outline_width_sampler : register(s0, space0);
Texture2D<float4> animation_mask : register(t1, space0);
SamplerState animation_sampler : register(s1, space0);
#define MATERIAL_REGISTER b1, space1
#else
Texture2D<float4> base_image : register(t0, space2);
SamplerState base_sampler : register(s0, space2);
#ifdef FP3D_VRM_SHADOW
Texture2D<float4> animation_mask : register(t1, space2);
SamplerState animation_sampler : register(s1, space2);
#else
// Slots 1 through 4 are the native scene shadow maps.
Texture2D<float4> normal_image : register(t5, space2);
SamplerState normal_sampler : register(s5, space2);
Texture2D<float4> shade_image : register(t6, space2);
SamplerState shade_sampler : register(s6, space2);
Texture2D<float4> shift_image : register(t7, space2);
SamplerState shift_sampler : register(s7, space2);
Texture2D<float4> emission_image : register(t8, space2);
SamplerState emission_sampler : register(s8, space2);
Texture2D<float4> matcap_image : register(t9, space2);
SamplerState matcap_sampler : register(s9, space2);
Texture2D<float4> rim_image : register(t10, space2);
SamplerState rim_sampler : register(s10, space2);
Texture2D<float4> animation_mask : register(t11, space2);
SamplerState animation_sampler : register(s11, space2);
#endif
#define MATERIAL_REGISTER b1, space3
#endif

cbuffer Material : register(MATERIAL_REGISTER) {
    float4 base_factor;
    float4 shade_factor_shift;
    float4 emission_factor_toony;
    float4 matcap_factor_gi;
    float4 rim_factor_mix;
    float4 rim_power_lift_cutoff_alpha;
    float4 outline_color_mix;
    float4 outline_mode_width_distance_pass;
    float4 uv_scroll_rotation_time;
    float4 material_flags; // Shading model, unlit, heading cosine and sine.
    float4 display; // Model scale about the feet, camera opacity, Iris linear target.
    float4 base_add;
    float4 pmx_sphere_multiply;
    float4 pmx_sphere_add;
    float4 pmx_toon_multiply;
    float4 pmx_toon_add;
    TextureTransform texture_transform[9];
};

struct VertexOut {
    float4 clip : SV_Position;
    float4 uv01 : TEXCOORD0;
    float4 uv23 : TEXCOORD1;
    float4 color : COLOR0;
    float3 world : TEXCOORD2;
    float3 normal : TEXCOORD3;
    nointerpolation float4 light : TEXCOORD4;
    nointerpolation float3 right : TEXCOORD5;
    nointerpolation float3 up : TEXCOORD6;
    nointerpolation float direct : TEXCOORD7;
    float depth : TEXCOORD8;
};

float2 rotate_uv(float2 uv, float radians) {
    float s, c;
    sincos(radians, s, c);
    return float2(c * uv.x - s * uv.y, s * uv.x + c * uv.y);
}

float2 transform_uv(float2 uv, TextureTransform transform) {
    return rotate_uv(uv * transform.offset_scale.zw, transform.rotation_coord_strength_enabled.x)
           + transform.offset_scale.xy;
}

float2 texture_uv(VertexOut v, int slot, float animation) {
    TextureTransform transform = texture_transform[slot];
    int coord = (int)transform.rotation_coord_strength_enabled.y;
    float2 uv = coord == 0 ? v.uv01.xy : coord == 1 ? v.uv01.zw :
                coord == 2 ? v.uv23.xy : v.uv23.zw;
    if (animation != 0.0) {
        uv = (rotate_uv(uv - 0.5, -uv_scroll_rotation_time.z * animation) + 0.5)
             + uv_scroll_rotation_time.xy * animation;
    }
    return transform_uv(uv, transform);
}

#ifdef FP3D_VRM_VERTEX
VertexOut main(float3 position : TEXCOORD0, float4 uv01 : TEXCOORD1, float4 color : TEXCOORD2,
               float4 offset : TEXCOORD3, float4 uv23 : TEXCOORD4, float3 normal : TEXCOORD5,
               uint4 joints0 : TEXCOORD6, uint4 joints1 : TEXCOORD7,
               float4 weights0 : TEXCOORD8, float4 weights1 : TEXCOORD9, uint2 morph_range : TEXCOORD10,
               uint skin_mode : TEXCOORD11, float3 sdef_center : TEXCOORD12, float3 sdef_delta : TEXCOORD13) {
    float3 unused_tangent = 0.0;
    deform_vrm_vertex(morph_range, joints0, joints1, weights0, weights1, position, normal, unused_tangent,
                      uv01, uv23, skin_mode, sdef_center, sdef_delta);
    apply_soft_pose(skin_mode, position, normal);
    VertexOut v;
    v.world = rotate_vrm_yaw(position, material_flags.zw) * display.x + offset.xyz + direct_and_translation.yzw;
    v.clip = mul(clip_from_world, float4(v.world, 1.0));
    v.depth = v.clip.w;
    v.normal = rotate_vrm_yaw(normal, material_flags.zw);
    v.uv01 = uv01;
    v.uv23 = uv23;
    v.color = color;
    v.light = light_direction_ambient;
    v.direct = direct_and_translation.x;
    v.right = normalize(clip_from_world[0].xyz);
    v.up = normalize(clip_from_world[1].xyz);
    if (outline_mode_width_distance_pass.w > 0.0 && v.clip.w > 0.0001) {
        float animation = uv_scroll_rotation_time.w;
        if (animation != 0.0)
            animation *= animation_mask.SampleLevel(animation_sampler, texture_uv(v, animation_slot, 0.0), 0).b;
        float width = outline_mode_width_distance_pass.y *
                      outline_width_image.SampleLevel(outline_width_sampler, texture_uv(v, width_slot, animation), 0).g;
        float4 normal_clip = mul(clip_from_world, float4(v.normal, 0.0));
        if (outline_mode_width_distance_pass.x == 1.0) {
            float4 displaced = v.clip + normal_clip * (width * display.x);
            if (displaced.w > 0.0001) {
                // Keep the shell behind the surface's original depth.
                displaced.z = max(displaced.z, v.clip.z * displaced.w / v.clip.w);
                v.clip = displaced;
            }
        } else {
            float aspect = length(clip_from_world[1].xyz) / length(clip_from_world[0].xyz);
            float2 projected = (normal_clip.xy - v.clip.xy * normal_clip.w / v.clip.w) * float2(aspect, 1.0);
            float max_distance = outline_mode_width_distance_pass.z;
            if (max_distance > 0.0)
                width *= min(1.0, max_distance / v.clip.w);
            v.clip.xy += projected * rsqrt(max(dot(projected, projected), 0.0000001)) *
                         float2(1.0 / aspect, 1.0) * (2.0 * width * v.clip.w);
        }
    }
    return v;
}
#elif defined(FP3D_VRM_SHADOW)
void main(VertexOut v) {
    float alpha_mode = rim_power_lift_cutoff_alpha.w;
    if (alpha_mode != 0.0) {
        float animation = uv_scroll_rotation_time.w;
        if (animation != 0.0)
            animation *= animation_mask.Sample(animation_sampler, texture_uv(v, animation_slot, 0.0)).b;
        float alpha = base_factor.a * base_image.Sample(base_sampler, texture_uv(v, base_slot, animation)).a + base_add.a;
        if (material_flags.x == 0.0)
            alpha *= v.color.a;
        clip(alpha - (alpha_mode == 1.0 ? rim_power_lift_cutoff_alpha.z : 0.5));
    }
}
#else
float3 srgb_to_linear(float3 c) {
    return lerp(c / 12.92, pow((c + 0.055) / 1.055, 2.4), step(0.04045, c));
}

float3 linear_to_srgb(float3 c) {
    c = saturate(c);
    return lerp(c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055, step(0.0031308, c));
}

float3 model_normal(VertexOut v, bool backface, float animation) {
    float3 n = normalize(v.normal) * (backface ? -1.0 : 1.0);
    if (texture_transform[normal_slot].rotation_coord_strength_enabled.w == 0.0)
        return n;
    float2 uv = texture_uv(v, normal_slot, animation);
    float2 tx = ddx(uv), ty = ddy(uv);
    float3 px = ddx(v.world), py = ddy(v.world);
    float det = tx.x * ty.y - tx.y * ty.x;
    float3 tangent = (px * ty.y - py * tx.y) * sign(det);
    tangent -= n * dot(n, tangent);
    float tangent_length = dot(tangent, tangent);
    if (tangent_length < 1e-20)
        return n;
    tangent *= rsqrt(tangent_length);
    float3 bitangent = cross(n, tangent);
    if (dot(bitangent, (py * tx.x - px * ty.x) * sign(det)) < 0.0)
        bitangent = -bitangent;
    float3 mapped = normal_image.Sample(normal_sampler, uv).xyz * 2.0 - 1.0;
    mapped.xy *= texture_transform[normal_slot].rotation_coord_strength_enabled.z;
    if (backface)
        mapped.xy = -mapped.xy;
    float3 shaded = tangent * mapped.x + bitangent * mapped.y + n * mapped.z;
    return dot(shaded, shaded) > 0.000001 ? normalize(shaded) : n;
}

float4 main(VertexOut v, bool front_face : SV_IsFrontFace) : SV_Target0 {
    float animation = uv_scroll_rotation_time.w;
    if (animation != 0.0)
        animation *= animation_mask.Sample(animation_sampler, texture_uv(v, animation_slot, 0.0)).b;
    float4 texel = base_image.Sample(base_sampler, texture_uv(v, base_slot, animation));
    bool toon = material_flags.x != 0.0;
    float4 base = float4(srgb_to_linear(texel.rgb), texel.a) * base_factor + base_add;
    base.a = saturate(base.a);
    if (!toon)
        base *= v.color;
    float alpha_mode = rim_power_lift_cutoff_alpha.w;
    if (alpha_mode == 1.0)
        clip(base.a - rim_power_lift_cutoff_alpha.z);
    if (alpha_mode == 2.0 && base.a <= 0.0)
        discard;
    float alpha = alpha_mode == 2.0 ? base.a : 1.0;
    bool outline = outline_mode_width_distance_pass.w != 0.0;
    float3 normal = model_normal(v, !outline && !front_face, animation);
    float3 sun = sun_direction_strength.w > 0.0 ? sun_direction_strength.xyz : v.light.xyz;
    float occlusion = sun_direction_strength.w > 0.0 ? sun_occlusion(v.world, normal) : 0.0;
    float direct_light = v.direct * (1.0 - occlusion);
    float3 local = local_eye_and_count.w > 0.0 ? local_lighting(v.world, normal) : 0.0;
    float3 lit = base.rgb;
    if (material_flags.x >= 2.0) {
        float ramp_y = 1.0 - saturate(0.5 + 0.5 * dot(normal, sun));
        float3 ramp = texture_transform[shade_slot].rotation_coord_strength_enabled.w > 0.0
                      ? srgb_to_linear(shade_image.Sample(shade_sampler, float2(0.5, ramp_y)).rgb)
                      : lerp(1.0, shade_factor_shift.rgb, smoothstep(0.45, 0.60, ramp_y));
        ramp = max(0.0, ramp * pmx_toon_multiply.rgb + pmx_toon_add.rgb);
        lit = base.rgb * (0.55 * v.light.w + ramp * (0.72 * direct_light + 0.8 * local));
        if (outline) {
            lit = outline_color_mix.rgb * lerp(1.0, lit, outline_color_mix.w);
        } else if (material_flags.x > 2.0) {
            float2 screen_uv = float2(dot(normal, v.right), -dot(normal, v.up)) * 0.5 + 0.5;
            float2 sphere_uv = material_flags.x == 5.0 ? texture_uv(v, matcap_slot, animation) : screen_uv;
            float3 sphere = srgb_to_linear(matcap_image.Sample(matcap_sampler, sphere_uv).rgb);
            sphere = sphere * pmx_sphere_multiply.rgb + pmx_sphere_add.rgb;
            lit = material_flags.x == 4.0 ? lit + sphere : lit * sphere;
        }
    } else if (toon) {
        float shift_sample = shift_image.Sample(shift_sampler, texture_uv(v, shift_slot, animation)).r;
        float shift = shade_factor_shift.w + shift_sample * texture_transform[shift_slot].rotation_coord_strength_enabled.z;
        float feather = max(1.0 - emission_factor_toony.w, 0.0001);
        float shade = saturate((dot(normal, sun) + shift + feather) / (2.0 * feather));
        float3 shadow_color = shade_factor_shift.rgb *
                              srgb_to_linear(shade_image.Sample(shade_sampler, texture_uv(v, shade_slot, animation)).rgb);
        float ambient = v.light.w * (1.0 + 0.18 * normal.y * (1.0 - matcap_factor_gi.w));
        float3 direct_color = lerp(shadow_color, base.rgb, shade);
        lit = base.rgb * ambient + direct_color * (direct_light + local);
        if (outline) {
            lit = outline_color_mix.rgb * lerp(1.0, lit, outline_color_mix.w);
        } else {
            float3 eye = normalize(local_eye_and_count.xyz - v.world);
            float rim_shape = pow(saturate(1.0 - dot(normal, eye) + rim_power_lift_cutoff_alpha.y),
                                  max(rim_power_lift_cutoff_alpha.x, 0.0001));
            float3 rim = rim_factor_mix.rgb * rim_shape;
            if (texture_transform[matcap_slot].rotation_coord_strength_enabled.w != 0.0) {
                float2 matcap_uv = float2(dot(normal, v.right), -dot(normal, v.up)) * 0.5 + 0.5;
                matcap_uv = transform_uv(matcap_uv, texture_transform[matcap_slot]);
                rim += matcap_factor_gi.rgb * srgb_to_linear(matcap_image.Sample(matcap_sampler, matcap_uv).rgb);
            }
            float3 rim_sample = srgb_to_linear(rim_image.Sample(rim_sampler, texture_uv(v, rim_slot, animation)).rgb);
            lit += rim * rim_sample * lerp(1.0, ambient + direct_light + local, rim_factor_mix.w);
        }
    } else if (material_flags.y == 0.0) {
        lit *= v.light.w + direct_light * saturate(dot(normal, sun)) + local;
    }
    if (!outline) {
        lit += emission_factor_toony.rgb *
               srgb_to_linear(emission_image.Sample(emission_sampler, texture_uv(v, emission_slot, animation)).rgb);
    }
    if (display.z != 0.0) {
        // The pack composites/fogs this HDR scene color. Applying native
        // display encoding or fog here would apply it twice.
        return float4(max(lit, 0.0), alpha * display.y);
    }
    float fog = saturate((v.depth - fog_color_start.w) * fog_inverse_range_and_padding.x);
    return float4(lerp(linear_to_srgb(lit), fog_color_start.rgb, fog), alpha * display.y);
}
#endif
