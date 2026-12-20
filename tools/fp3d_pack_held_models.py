"""Bake the local prop gallery into indexed lit vertex-colour meshes for SDL GPU."""
import json
from pathlib import Path
import struct
import sys
import math
from io import BytesIO
from PIL import Image

def split_animation(verts, indices, parts):
    """Keep complete triangles together. HPM1's spare vertex byte records the moving group."""
    if not parts:
        return verts, indices
    assert len(indices) == parts["count"] * 3
    tags = bytearray(len(indices))
    for start, length, tag in parts["moving"]:
        assert tag in (1, 2, 3) and start % 3 == length % 3 == 0 and start+length <= len(tags)
        tags[start:start+length] = bytes([tag]) * length
    assert len(set(tags)) == 2 and 0 in tags
    out = bytearray()
    order = []
    remap = {}
    for moving in (False, True):
        for index, tag in zip(indices, tags, strict=True):
            if bool(tag) != moving:
                continue
            key = index, tag
            if key not in remap:
                remap[key] = len(out)//16
                out.extend(verts[index*16:index*16+16])
                out[-1] = tag
            order.append(remap[key])
    if 3 in tags:
        # Only the end cap is visible in the gallery. Give it a dark inset
        # during the moving frames without altering the resting silhouette.
        cap = [v[:3] for v in struct.iter_unpack("<3h3h4B", out) if v[-1] == 3]
        lo, hi = (list(map(fn, zip(*cap))) for fn in (min, max))
        center = [(a+b)/2 for a,b in zip(lo, hi)]
        w, d = (hi[0]-lo[0])*.34, (hi[2]-lo[2])*.36
        h = w*1.65
        center[1] += h
        center[0] += h*.23
        for axis in range(3):
            for sign in (-1, 1):
                base = len(out)//16
                normal = [0, 0, 0]
                normal[axis] = sign*32767
                for a,b in [(-1,-1),(1,-1),(1,1),(-1,1)]:
                    p = [0, 0, 0]
                    p[axis],p[(axis+1)%3],p[(axis+2)%3] = sign,a,b*sign
                    xyz = [round(c+q*r) for c,q,r in zip(center,p,[w,h,d])]
                    xyz[0] += round(.23*(xyz[1]-center[1]))
                    out.extend(struct.pack("<3h3h4B", *xyz, *normal, 56, 59, 66, 4))
                order.extend(base+i for i in (0,1,2,0,2,3))
    return out, order


def compact_held_geometry(verts, indices):
    """Compact packed HPM1 without moving vertices or resampling their attributes."""
    # Keep one copy of *every* distinct packed record, not just indexed
    # vertices. The loader derives support-hand placement and moving-part
    # bounds from the vertex array, including samples on degenerate faces.
    # First occurrence order preserves the body / moving / recessed ranges.
    packed = bytearray()
    seen = {}
    old_to_new = []
    positions = []
    for start in range(0, len(verts), 16):
        record = bytes(verts[start:start + 16])
        if record not in seen:
            seen[record] = len(positions)
            positions.append(struct.unpack_from("<3h", record) + (record[15],))
            packed.extend(record)
        old_to_new.append(seen[record])

    kept = []
    for offset in range(0, len(indices), 3):
        a, b, c = (old_to_new[i] for i in indices[offset:offset + 3])
        x, y, z = positions[a], positions[b], positions[c]
        # Equal quantized positions AND equal group get exactly the same
        # pose, clip and raster coordinates. Distinct collinear points can
        # round differently after transforms; keep even these, and all
        # arbitrarily skinny faces, rather than accepting a pixel error.
        if x == y or x == z or y == z:
            continue
        kept.extend((a, b, c))
    if not kept:
        raise ValueError("Refusing to emit an empty held mesh")
    return packed, kept


def bake(path, parts):
    raw = path.read_bytes()
    length = struct.unpack_from("<I", raw, 12)[0]
    doc = json.loads(raw[20:20+length])
    data = memoryview(raw)[28+length:]
    def view(i):
        v = doc["bufferViews"][i]
        start = v.get("byteOffset", 0)
        return data[start:start+v["byteLength"]]
    def values(i):
        a = doc["accessors"][i]
        fmt = {("VEC3",5126):"3f",("VEC2",5126):"2f",
               ("SCALAR",5123):"H",("SCALAR",5125):"I"}[a["type"],a["componentType"]]
        buf = view(a["bufferView"])
        assert len(buf)==struct.calcsize("<"+fmt)*a["count"]
        return struct.iter_unpack("<"+fmt, buf)
    matrix = doc["nodes"][1]["matrix"]
    scale = [matrix[i] for i in (0,5,10)]
    images = [Image.open(BytesIO(view(im["bufferView"]))).convert("RGB") for im in doc["images"]]
    verts = bytearray()
    indices = []
    for obj in doc["meshes"]:
        for part in obj["primitives"]:
            mat = doc["materials"][part["material"]]["pbrMetallicRoughness"]
            tex = images[doc["textures"][mat["baseColorTexture"]["index"]]["source"]]
            rgb = [255*v**(1/2.2) for v in mat.get("baseColorFactor",[1]*4)[:3]]
            attr = part["attributes"]
            start = len(verts)//16
            for pos,nrm,(u,v) in zip(*(values(attr[k]) for k in ("POSITION","NORMAL","TEXCOORD_0")),strict=True):
                point = [x*s for x,s in zip(pos,scale)]
                normal = [x/s for x,s in zip(nrm,scale)]
                norm = math.hypot(*normal) or 1
                color = tex.getpixel((int(u%1*tex.width),int(v%1*tex.height)))
                shade = [min(255,round(7+b*(.27+.78*c/255))) for b,c in zip(rgb,color)]
                verts.extend(struct.pack("<3h3h3Bx", *(round(x*10000) for x in point),
                                          *(round(x*32767/norm) for x in normal),*shade))
            indices.extend(start+i for i, in values(part["indices"]))
    verts, indices = split_animation(verts, indices, parts)
    verts, indices = compact_held_geometry(verts, indices)
    assert max(indices)<len(verts)//16<=65535
    return struct.pack("<II",len(verts)//16,len(indices))+verts+struct.pack("<%dH"%len(indices),*indices)

def main():
    src = Path(sys.argv[1])
    dest = Path(sys.argv[2])
    items = json.loads((src/"index.json").read_bytes())["items"]
    parts = json.loads((src.parent/"udp-detailed"/"moving-parts.json").read_bytes())
    meshes = {}
    payload = bytearray()
    table = bytearray()
    for key, row in sorted(items.items()):
        file = row["file"]
        if file not in meshes:
            blob = bake(src/file, parts.get(file))
            meshes[file] = (len(payload),len(blob))
            payload.extend(blob)
        # The attachment metadata takes precedence over the visual style.
        if row["hand"] == "left":
            mode = 2
        elif row["leftIK"]:
            mode = 1
        elif row["skill"] == "pistol":
            mode = 0
        else:
            mode = 3
        name = key.encode()
        table.extend(struct.pack("<BBII3f",len(name),mode,*meshes[file],*(row["leftIK"] or [0]*3))+name)
    dest.write_bytes(struct.pack("<4sII",b"HPM1",len(items),len(table))+table+payload)
    print(len(items),len(meshes),len(payload))
if __name__=="__main__":
    main()
