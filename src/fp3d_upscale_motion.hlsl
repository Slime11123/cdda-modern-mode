// Camera-only motion for static geometry. The caller must supply real motion
// vectors for moving geometry or explicitly lower history confidence there.
cbuffer Reprojection : register(b0, space2)
{
    row_major float4x4 previous_from_current;
    float2 jitter_pixels;
    uint2 extent;
    float2 previous_jitter_pixels;
    uint reset_history;
    uint reprojection_padding;
};
Texture2D<float> scene_depth : register(t0, space0);
Texture2D<float4> current_color : register(t1, space0);
Texture2D<float4> previous_color : register(t2, space0);
SamplerState point_clamp : register(s0, space0);
SamplerState current_filter : register(s1, space0);
SamplerState history_filter : register(s2, space0);
RWTexture2D<float2> motion_pixels : register(u0, space1);
RWTexture2D<float> history_reactive : register(u1, space1);

[numthreads(8, 8, 1)]
void main(uint3 pixel : SV_DispatchThreadID)
{
    if (any(pixel.xy >= extent)) {
        return;
    }

    const float2 position = float2(pixel.xy) + 0.5;
    const float2 uv = position / float2(extent);
    const float z = scene_depth.SampleLevel(point_clamp, uv, 0);
    float2 motion = 0.0;
    float2 previous_uv = uv;
    bool valid_history = false;
    if (z >= 0.0 && z < 1.0) {
        const float4 previous = mul(previous_from_current, float4(uv * float2(2.0, -2.0) +
                                                                 float2(-1.0, 1.0), z, 1.0));
        if (previous.w > 0.00001) {
            const float2 previous_pixel = (previous.xy / previous.w * float2(0.5, -0.5) + 0.5) *
                                          float2(extent);
            const float2 candidate = previous_pixel - position + jitter_pixels;
            if (all(abs(candidate) <= float2(extent))) {
                motion = candidate;
                previous_uv = (previous_pixel + previous_jitter_pixels) / float2(extent);
                valid_history = all(previous_uv >= 0.0) && all(previous_uv <= 1.0);
            }
        }
    }
    motion_pixels[pixel.xy] = motion;

    // Dynamic/transparent surfaces do not yet have an object velocity.
    // Prefer current samples where the camera-only history diverges visibly.
    float reactive = 0.0;
    if (!reset_history) {
        if (valid_history) {
            const float3 before = previous_color.SampleLevel(history_filter, previous_uv, 0).rgb;
            const float3 now = current_color.SampleLevel(current_filter, uv, 0).rgb;
            const float3 delta = abs(now - before);
            reactive = 0.85 * smoothstep(0.08, 0.30, max(delta.r, max(delta.g, delta.b)));
        } else {
            reactive = 0.85;
        }
    }
    history_reactive[pixel.xy] = reactive;
}
