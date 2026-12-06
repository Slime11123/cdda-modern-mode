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
uint smooth_corner_channel(uint center, uint x, uint z, uint diagonal) {
    if (center == 0) return 0;
    diagonal = x && z && diagonal ? diagonal : center;
    return (center + (x ? x : center) + (z ? z : center) + diagonal + 2u) / 4u;
}
uint slab_corners(int3 cell, uint center) {
    if (center == 0) return 0;
    uint2 x = uint2(light_at(cell + int3(-1,0,0)), light_at(cell + int3(1,0,0)));
    uint2 z = uint2(light_at(cell + int3(0,-1,0)), light_at(cell + int3(0,1,0)));
    uint packed = 0;
    [unroll] for (uint i = 0; i < 4; ++i) {
        uint u = i & 1;
        uint v = i >> 1;
        uint diagonal = light_at(cell + int3(int(u) * 2 - 1, int(v) * 2 - 1, 0));
        uint block = smooth_corner_channel(center & 15, x[u] & 15, z[v] & 15, diagonal & 15);
        uint sky = smooth_corner_channel(center >> 4, x[u] >> 4, z[v] >> 4, diagonal >> 4);
        packed |= (block | (sky << 4)) << (8 * i);
    }
    return packed;
}
uint wall_slope(uint base, uint before, uint after) {
    if (!base || !before || !after) return 0;
    int d = int(after) - int(before);
    return d >= 3 ? 1u : d <= -3 ? 2u : 0u;
}
uint2 wall_receivers(int3 center, uint local) {
    const int3 offsets[6] = {int3(1,0,0),int3(-1,0,0),int3(0,1,0),int3(0,-1,0),int3(0,0,1),int3(0,0,-1)};
    uint2 words = uint2(0,0);
    [unroll] for (uint i = 0; i < 6; ++i) {
        int3 cell = center + offsets[i];
        uint actual = light_at(cell);
        uint lamp = i == 5 ? actual & 15 : max(local & 15, actual & 15);
        uint natural = i == 5 ? actual >> 4 : max(local >> 4, actual >> 4);
        if (i < 4) {
            words.x |= (lamp | (natural << 4)) << (8 * i);
            int3 axis = i < 2 ? int3(0,1,0) : int3(1,0,0);
            uint before = light_at(cell - axis);
            uint after = light_at(cell + axis);
            words.y |= wall_slope(actual >> 4, before >> 4, after >> 4) << (16 + 2 * i);
            words.y |= wall_slope(actual & 15, before & 15, after & 15) << (24 + 2 * i);
        } else {
            words.y |= (lamp | (natural << 4)) << (8 * (i - 4));
        }
    }
    return words;
}
[numthreads(64,1,1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID) {
    uint4 job = jobs.Load4(group.x * 16);
    if (thread.x >= job.y) return;
    uint i = job.x + thread.x;
    uint2 packed = uint2(0,0);
    if (job.z & 1) {
        packed.x = 240 | job.w;
    } else {
        precise float3 p = asfloat(instances.Load3(i * 48)) + anchor_floor.xyz;
        precise float z = p.y / anchor_floor.w;
        int iz = int(z >= 0 ? floor(z + 0.5) : ceil(z - 0.5));
        int3 cell = int3(int(floor(p.x)), int(floor(p.z)), iz) + origin_delta.xyz;
        uint light = light_at(cell);
        if (job.z & 2) {
            packed = wall_receivers(cell, light);
        } else if (job.z & 8) {
            int3 under = cell + int3(0,0,-1);
            packed.x = slab_corners(cell, light);
            packed.y = slab_corners(under, light_at(under));
        } else {
            packed.x = light | job.w;
        }
    }
    lights.Store2(i * 8, packed);
}