// Keep original instance indices (including Iris light indices) and only zero
// commands for which every resident instance is strictly outside the camera.
ByteAddressBuffer draws : register(t0, space0);
ByteAddressBuffer instances : register(t1, space0);
ByteAddressBuffer bounds : register(t2, space0);
RWByteAddressBuffer outputDraws : register(u0, space1);
cbuffer Camera : register(b0, space2) {
    float4 planes[6];
    uint4 counts;
};
groupshared uint visible;
bool intersects(float3 center, float3 extent) {
    [unroll] for (int i = 0; i < 6; ++i) {
        float4 p = planes[i];
        // Extra one-tile guard band accommodates projection jitter and rounding.
        float edge = dot(p.xyz, center) + p.w + dot(abs(p.xyz), extent + 1.0);
        if (edge < -0.001) return false;
    }
    return true;
}
[numthreads(64,1,1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID) {
    uint i = group.x;
    if (i >= counts.x) return;
    uint4 command = draws.Load4(i * 20);
    uint first = draws.Load(i * 20 + 16);
    float4 center = asfloat(bounds.Load4(i * 32));
    float4 extent = asfloat(bounds.Load4(i * 32 + 16));
    bool eligible = extent.w == 1 && command.y <= 256 &&
                    first <= counts.y && command.y <= counts.y - first;
    if (thread.x == 0) visible = 0;
    GroupMemoryBarrierWithGroupSync();
    if (eligible) {
        for (uint j = thread.x; j < command.y; j += 64) {
            float3 position = asfloat(instances.Load3((first + j) * 48));
            if (intersects(position + center.xyz, extent.xyz)) InterlockedOr(visible, 1);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (thread.x == 0) {
        if (eligible && visible == 0) command.y = 0;
        outputDraws.Store4(i * 20, command);
        outputDraws.Store(i * 20 + 16, first);
    }
}
