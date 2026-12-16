struct Segment {
    float4 head;
    float4 tail;
    float4 color;
    float4 shape;
};
struct V {
    float4 pos : SV_Position;
    float2 coordinate : TEXCOORD0;
    nointerpolation float4 color : COLOR0;
    nointerpolation float4 shape : TEXCOORD1;
    nointerpolation float2 inverse_size : TEXCOORD2;
};
#ifdef FP3D_PROJECTILE_VERTEX
cbuffer Projectiles : register(b0, space1) {
    float4 inverse_extent;
    Segment segments[12];
};
V main(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    const float2 corners[6] = {float2(0, -1), float2(1, -1), float2(0, 1),
                               float2(0, 1), float2(1, -1), float2(1, 1)};
    float2 corner = corners[vertex];
    Segment s = segments[instance];
    float2 a = s.tail.xy / s.tail.w;
    float2 b = s.head.xy / s.head.w;
    float2 direction = (b - a) / inverse_extent.xy;
    float distance = length(direction);
    direction = distance > 0.01 ? direction / distance : float2(0, 1);
    float2 normal = float2(-direction.y, direction.x);
    float2 offset = inverse_extent.xy * (normal * corner.y * s.shape.x * 2
                       + direction * (corner.x * 2 - 1) * max(0.0, 3.0 - distance));
    float4 endpoint = lerp(s.tail, s.head, corner.x);
    V o;
    o.pos = float4((lerp(a, b, corner.x) + offset) * endpoint.w, endpoint.zw);
    o.coordinate = corner;
    o.color = s.color;
    o.shape = s.shape;
    o.inverse_size = inverse_extent.xy;
    return o;
}
#else
Texture2D<float> scene_depth : register(t0, space2);
SamplerState depth_sampler : register(s0, space2);
float4 main(V i) : SV_Target0 {
    const float depth = scene_depth.SampleLevel(depth_sampler, i.pos.xy * i.inverse_size, 0);
    if (i.pos.z > depth + 0.00012f) {
        discard;
    }
    const float x = i.coordinate.x;
    const float y = abs(i.coordinate.y);
    if (i.shape.w > 0.5f) {
        const float core = 1.0f - smoothstep(0.16f, 0.30f, y);
        const float glow = 1.0f - smoothstep(0.44f, 0.64f, y);
        const float alpha = (0.14f + 0.39f * glow + 0.46f * core) * (1.0f - smoothstep(0.85f, 1.0f, y));
        return float4(lerp(i.color.rgb, float3(1, 0.961f, 0.769f), core), x * i.shape.z * alpha);
    }
    float width = 0.72f;
    if (i.shape.y == 1.0f) {
        // Arrow: narrow shaft, a pointed tip, and short fletching.
        width = max(0.27f, max(x < 0.19f ? 0.52f - 0.55f * x : 0.0f,
                               x > 0.72f ? (1.0f - x) * 3.45f : 0.0f));
    }
    const float edge = 1.0f - smoothstep(width - 0.2f, width + 0.14f, y);
    const float taper = i.shape.y == 0.0f ? smoothstep(0.0f, 0.72f, x) : smoothstep(0.0f, 0.22f, x);
    float a = edge * taper * i.shape.z;
    return float4(lerp(i.color.rgb, float3(1, 1, 1), saturate(1 - y * 2) * 0.4f), a);
}
#endif
