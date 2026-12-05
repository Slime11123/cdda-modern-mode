// Iris local-light volume; resident geometry remains in its original GPU stream.
ByteAddressBuffer instances : register(t0, space0);
ByteAddressBuffer volume : register(t1, space0);
ByteAddressBuffer jobs : register(t2, space0);
RWByteAddressBuffer lights : register(u0, space1);
cbuffer View : register(b0, space2) {
    int4 origin_delta;
    uint4 extent;
    float4 anchor_floor;
};
uint light_at(int3 p) {
    if (any(p < 0) || any(uint3(p) >= extent.xyz)) return 0;
    uint3 u = uint3(p);
    return volume.Load(4 * ((u.z * extent.y + u.y) * extent.x + u.x));
}
uint sky_at(int3 p) { return (light_at(p) >> 4) & 15; }
[numthreads(64,1,1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID) {
    uint4 job = jobs.Load4(group.x * 16);
    if (thread.x >= job.y) return;
    uint i = job.x + thread.x;
    uint packed;
    if (job.z & 1) {
        packed = 240 | job.w;
    } else {
        precise float3 p = asfloat(instances.Load3(i * 48)) + anchor_floor.xyz;
        precise float z = p.y / anchor_floor.w;
        int iz = int(z >= 0 ? floor(z + 0.5) : ceil(z - 0.5));
        int3 cell = int3(int(floor(p.x)), int(floor(p.z)), iz) + origin_delta.xyz;
        packed = light_at(cell);
        if (job.z & 2) {
            packed |= 0x80000000u;
            if (job.z & 4) packed |= 0x10000000u;
            packed |= sky_at(cell + int3(1,0,0)) << 8;
            packed |= sky_at(cell + int3(-1,0,0)) << 12;
            packed |= sky_at(cell + int3(0,1,0)) << 16;
            packed |= sky_at(cell + int3(0,-1,0)) << 20;
            packed |= sky_at(cell + int3(0,0,1)) << 24;
        } else {
            packed |= job.w;
        }
    }
    lights.Store(i * 4, packed);
}
