#!/usr/bin/env python3
"""Extract the six player actions from Quaternius Standard 1.0 for offline use."""

import argparse
import hashlib
import json
from pathlib import Path
import struct


SOURCE_SHA256 = "1b7bf67866360665426bb99e4c71bd619f19b408453c24e30f0c3071601eee5c"
CLIPS = {
    "Idle_Loop": "Idle",
    "Walk_Loop": "Walk",
    "Sprint_Loop": "Run",
    "Crouch_Idle_Loop": "Crouch Idle",
    "Crouch_Fwd_Loop": "Crouch Walk",
    "Death01": "Death",
}
COMPONENTS = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}


def read_glb(source):
    blob = source.read_bytes()
    if hashlib.sha256(blob).hexdigest() != SOURCE_SHA256:
        raise ValueError("Expected the published Godot Standard 1.0 GLB")
    json_size = struct.unpack_from("<I", blob, 12)[0]
    document = json.loads(blob[20:20 + json_size])
    return document, blob[28 + json_size:]


def extract(source, output):
    original, data = read_glb(source)
    rig = []
    node_indices = {}
    for index, node in enumerate(original["nodes"]):
        if "mesh" in node:
            continue
        node_indices[index] = len(rig)
        rig.append(dict(node))
    for node in rig:
        if "children" in node:
            node["children"] = [node_indices[child] for child in node["children"] if child in node_indices]

    binary = bytearray()
    accessors = []
    views = []
    packed = {}

    def copy_accessor(source_index, stationary_hips=None):
        source_accessor = original["accessors"][source_index]
        kind = source_accessor["type"]
        components = COMPONENTS[kind]
        count = source_accessor["count"]
        view = original["bufferViews"][source_accessor["bufferView"]]
        if source_accessor["componentType"] != 5126 or "byteStride" in view or "sparse" in source_accessor:
            raise ValueError("Unexpected keyframe storage in the source GLB")
        start = view.get("byteOffset", 0) + source_accessor.get("byteOffset", 0)
        values = data[start:start + count * components * 4]
        if stationary_hips is not None:
            # The static root rotates -90 degrees around X, so local Z is height.
            horizontal_x, horizontal_y, _ = stationary_hips
            values = b"".join(struct.pack("<3f", horizontal_x, horizontal_y, z)
                              for _, _, z in struct.iter_unpack("<3f", values))
        identity = (kind, values)
        if identity in packed:
            return packed[identity]
        index = len(accessors)
        packed[identity] = index
        accessor = {"bufferView": len(views), "componentType": 5126, "count": count, "type": kind}
        for name in ("min", "max"):
            if kind == "SCALAR" and name in source_accessor:
                accessor[name] = source_accessor[name]
        accessors.append(accessor)
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(values)})
        binary.extend(values)
        return index

    animations = []
    sources = {clip["name"]: clip for clip in original["animations"]}
    for source_name, game_name in CLIPS.items():
        clip = sources[source_name]
        channels = []
        samplers = []
        for channel in clip["channels"]:
            target = channel["target"]
            bone = original["nodes"][target["node"]]
            if not bone["name"].startswith("DEF-"):
                continue
            hips_translation = target["path"] == "translation" and bone["name"] == "DEF-hips"
            if target["path"] != "rotation" and not hips_translation:
                continue
            sampler = clip["samplers"][channel["sampler"]]
            if sampler.get("interpolation", "LINEAR") != "LINEAR":
                raise ValueError("Unexpected interpolation in the source GLB")
            channels.append({"sampler": len(samplers), "target": {
                "path": target["path"], "node": node_indices[target["node"]]
            }})
            samplers.append({"input": copy_accessor(sampler["input"]),
                             "output": copy_accessor(sampler["output"], bone["translation"] if hips_translation else None)})
        animations.append({"name": game_name, "channels": channels, "samplers": samplers,
                           "extras": {"sourceClip": source_name}})

    roots = original["scenes"][original.get("scene", 0)]["nodes"]
    document = {
        "asset": {"version": "2.0", "generator": "CDDA Modern Mode animation packer",
                  "extras": {"source": "Quaternius Universal Animation Library Standard 1.0",
                             "sourceSHA256": SOURCE_SHA256}},
        "scene": 0, "scenes": [{"nodes": [node_indices[node] for node in roots]}],
        "nodes": rig, "animations": animations, "accessors": accessors,
        "bufferViews": views, "buffers": [{"byteLength": len(binary)}],
    }
    encoded = json.dumps(document, separators=(",", ":")).encode("utf-8")
    encoded += b" " * (-len(encoded) % 4)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(struct.pack("<4sIIII", b"glTF", 2, 28 + len(encoded) + len(binary),
                                   len(encoded), 0x4E4F534A)
                       + encoded + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    extract(args.source, args.output)


if __name__ == "__main__":
    main()
