#!/usr/bin/env python3
"""Build the offline activity animation banks from locally inspected source GLBs."""

import argparse
from bisect import bisect_right
from dataclasses import dataclass
from functools import lru_cache
import hashlib
import json
import math
from pathlib import Path
import struct


@dataclass(frozen=True)
class Clip:
    name: str
    original: str
    loop: bool = False
    start: float = 0.0
    end: float | None = None
    reverse: bool = False
    duration_scale: float = 1.0


UAL1 = (
    Clip("Swim", "Swim_Fwd_Loop", True),
    Clip("Tread Water", "Swim_Idle_Loop", True),
    Clip("Driving", "Driving_Loop", True),
    Clip("Seated", "Sitting_Idle_Loop", True),
    Clip("Melee", "Sword_Attack"),
    Clip("Aim", "Pistol_Aim_Neutral", True),
    Clip("Fire", "Pistol_Shoot"),
    Clip("Reload", "Pistol_Reload"),
    Clip("Hit", "Hit_Chest"),
    Clip("Kneel Down", "Fixing_Kneeling", end=1.3),
    Clip("Kneeling Work", "Fixing_Kneeling", True, 1.3, 4.1),
    Clip("Stand From Kneel", "Fixing_Kneeling", start=4.1),
    Clip("Talk", "Idle_Talking_Loop", True),
    Clip("Pick Up High", "PickUp_Table"),
    Clip("Door Interact", "Interact", duration_scale=.55),
)

UAL2 = (
    Clip("Harvest", "Farm_Harvest", True),
    Clip("Plant", "Farm_PlantSeed", True),
    Clip("Water", "Farm_Watering", True),
    Clip("Chop Tree", "TreeChopping_Loop", True),
    Clip("Lie Down", "LayToIdle", reverse=True),
    Clip("Get Up", "LayToIdle"),
    Clip("Eat", "Consume"),
    Clip("Drink", "Consume", duration_scale=1.18),
    Clip("Think", "Idle_TalkingPhone_Loop", True),
    Clip("Search", "Chest_Open", True, .27, .93),
)

MESH2MOTION = (
    Clip("Standing Work", "sitting-writing", True),
    Clip("Build", "hammering", True),
    Clip("Sleep", "sleeping", True),
    Clip("Light Exercise", "jumping-jacks", True, duration_scale=1.35),
    Clip("Moderate Exercise", "jumping-jacks", True),
    Clip("Active Exercise", "pushup", True),
    Clip("Hard Exercise", "burpee", True),
    Clip("Listen", "idle-listening", True),
)

UAL1_KNEELING = (Clip("Pick Up Low", "PickUp_Kneeling"),)

UAL1_HASH = "1b7bf67866360665426bb99e4c71bd619f19b408453c24e30f0c3071601eee5c"
UAL2_HASH = "8cee20ab1bc55130092447e810e26df22dd2803eccc54f52137a7d54d7ab88a8"
# CC0 redistribution credited by tosijs-3d, pinned before extracting just PickUp_Kneeling.
# https://cdn.tosijs.net/quaternius/UAL1_core.glb?v=5
UAL1_KNEELING_HASH = "7d86329f521f445b245b8ebf18db9fd5e5ed2344684ab402f7d42bf23eb75ba0"
MESH2MOTION_REVISION = "342da14956893dab0d2a4687588c2ce09f423e01"


def role_names():
    names = {
        "pelvis": "hips", "spine_01": "spine.001", "spine_02": "spine.002",
        "spine_03": "spine.003", "neck_01": "neck", "head": "head",
    }
    for suffix, side in (("l", "L"), ("r", "R")):
        for source, target in (("clavicle", "shoulder"), ("upperarm", "upper_arm"),
                               ("lowerarm", "forearm"), ("hand", "hand"), ("thigh", "thigh"),
                               ("calf", "shin"), ("foot", "foot"), ("ball", "toe")):
            names[f"{source}_{suffix}"] = f"{target}.{side}"
        for finger in ("thumb", "index", "middle", "ring", "pinky"):
            target = finger if finger == "thumb" else f"f_{finger}"
            for part in ("01", "02", "03"):
                names[f"{finger}_{part}_{suffix}"] = f"{target}.{part}.{side}"
    return {name: f"DEF-{target}" for name, target in names.items()}


ROLE_NAMES = role_names()


@lru_cache
def read_glb(path):
    blob = path.read_bytes()
    magic, version, length, size, tag = struct.unpack_from("<4sIIII", blob)
    if (magic, version, length, tag) != (b"glTF", 2, len(blob), 0x4E4F534A):
        raise ValueError(f"Invalid GLB header in {path}")
    document = json.loads(blob[20:20 + size])
    binary_size, binary_tag = struct.unpack_from("<I4s", blob, 20 + size)
    binary = blob[28 + size:]
    if binary_size != len(binary) or binary_tag != b"BIN\0" or len(document["buffers"]) != 1:
        raise ValueError(f"Expected one uncompressed embedded buffer in {path}")
    return document, binary


def skeleton(document):
    rig = []
    node_indices = {}
    for index, node in enumerate(document["nodes"]):
        if "mesh" in node:
            continue
        node_indices[index] = len(rig)
        result = {key: node[key] for key in ("name", "translation", "rotation", "scale", "children") if key in node}
        name = result.get("name", "")
        result["name"] = ROLE_NAMES.get(name.lower(), name)
        rig.append(result)
    for node in rig:
        if "children" in node:
            node["children"] = [node_indices[child] for child in node["children"] if child in node_indices]
    roots = [node_indices[i] for i in document["scenes"][document.get("scene", 0)]["nodes"] if i in node_indices]
    return rig, roots, node_indices


def read_values(document, binary, index):
    item = document["accessors"][index]
    view = document["bufferViews"][item["bufferView"]]
    count = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}[item["type"]]
    code, width = {5126: ("f", 4), 5122: ("h", 2)}[item["componentType"]]
    start = view.get("byteOffset", 0) + item.get("byteOffset", 0)
    stride = view.get("byteStride", width * count)
    values = [struct.unpack_from(f"<{count}{code}", binary, start + i * stride) for i in range(item["count"])]
    if item.get("normalized"):
        values = [tuple(max(-1.0, v / 32767.0) for v in row) for row in values]
    return values


def blend(a, b, amount, rotation):
    if rotation and sum(x * y for x, y in zip(a, b)) < 0:
        b = tuple(-v for v in b)
    value = tuple(x + amount * (y - x) for x, y in zip(a, b))
    if rotation:
        norm = math.hypot(*value)
        return tuple(v / norm for v in value)
    return value


def sample(times, values, t, rotation, step):
    after = bisect_right(times, t)
    if after == 0:
        return blend(values[0], values[0], 0, rotation)
    if after == len(times) or step:
        return blend(values[after - 1], values[after - 1], 0, rotation)
    amount = (t - times[after - 1]) / (times[after] - times[after - 1])
    return blend(values[after - 1], values[after], amount, rotation)


class Bank:
    def __init__(self, first_source, read_skeleton=skeleton):
        first, _ = read_glb(first_source)
        self.read_skeleton = read_skeleton
        rig, roots, _ = self.read_skeleton(first)
        self.init_rig(rig, roots)

    def init_rig(self, rig, roots):
        self.rig, self.roots = rig, roots
        self.data = bytearray()
        self.views = []
        self.accessors = []
        self.cache = {}
        self.animations = []

    def accessor(self, kind, rows):
        binary = b"".join(struct.pack(f"<{len(row)}f", *row) for row in rows)
        key = kind, binary
        previous = self.cache.get(key)
        if previous is not None:
            return previous
        index = len(self.accessors)
        self.cache[key] = index
        self.views.append({"buffer": 0, "byteOffset": len(self.data), "byteLength": len(binary)})
        item = {"type": kind, "componentType": 5126, "count": len(rows), "bufferView": index}
        if kind == "SCALAR":
            item.update(min=[rows[0][0]], max=[rows[-1][0]])
        self.accessors.append(item)
        self.data.extend(binary)
        return index

    def add(self, source, spec, separate=False, keep_hips_height=True):
        document, binary = read_glb(source)
        rig, roots, indices = self.read_skeleton(document)
        if rig != self.rig or roots != self.roots:
            raise ValueError(f"Skeleton differs from the first source in this bank: {source}")
        original = document["animations"][0] if separate else next(
            clip for clip in document["animations"] if clip["name"] == spec.original)
        length = max(document["accessors"][track["input"]]["max"][0] for track in original["samplers"])
        end = spec.end if spec.end is not None else length
        duration = (end - spec.start) * spec.duration_scale
        frames = 1 + max(1, math.ceil(duration * 30 - .0001))
        frame_times = [duration * i / (frames - 1) for i in range(frames)]
        time_accessor = self.accessor("SCALAR", [(t,) for t in frame_times])
        samplers = []
        channels = []
        for channel in original["channels"]:
            target = channel["target"]
            node = indices.get(target["node"])
            if node is None:
                continue
            name = rig[node]["name"]
            rotation = target["path"] == "rotation"
            hips_translation = keep_hips_height and name == "DEF-hips" and target["path"] == "translation"
            if not name.startswith("DEF-") or not (rotation or hips_translation):
                continue
            sampler = original["samplers"][channel["sampler"]]
            times = [row[0] for row in read_values(document, binary, sampler["input"])]
            values = read_values(document, binary, sampler["output"])
            method = sampler.get("interpolation", "LINEAR")
            if method not in {"LINEAR", "STEP"} or len(times) != len(values):
                raise ValueError(f"Unexpected sampler in {original['name']}")
            keys = []
            for clock in frame_times:
                t = end - clock / spec.duration_scale if spec.reverse else spec.start + clock / spec.duration_scale
                value = sample(times, values, t, rotation, method == "STEP")
                if hips_translation:
                    x, y, _ = rig[node]["translation"]
                    value = (x, y, value[2])  # The root rotates local Z into the game's up axis.
                if spec.loop and keys:
                    seam = min(.16, duration * .2)
                    mix = max(0, (clock - duration + seam) / seam)
                    value = blend(value, keys[0], min(1.0, mix), rotation)
                keys.append(value)
            channels.append({"sampler": len(samplers), "target": {"node": node, "path": target["path"]}})
            samplers.append({"input": time_accessor, "output": self.accessor("VEC4" if rotation else "VEC3", keys)})
        self.animations.append({"name": spec.name, "channels": channels, "samplers": samplers,
                                "extras": {"sourceClip": original["name"], "loops": spec.loop,
                                           "sourceRange": [spec.start, end], "reversed": spec.reverse,
                                           "durationScale": spec.duration_scale, "duration": duration,
                                           "sourceFile": source.name}})

    def write(self, path, source, license_id="CC0-1.0"):
        document = {"asset": {"version": "2.0", "generator": "CDDA Modern Mode animation packer",
                              "extras": {"source": source, "license": license_id}},
                    "scene": 0, "scenes": [{"nodes": self.roots}], "nodes": self.rig,
                    "animations": self.animations, "accessors": self.accessors,
                    "bufferViews": self.views, "buffers": [{"byteLength": len(self.data)}]}
        encoded = json.dumps(document, separators=(",", ":")).encode()
        encoded += b" " * (-len(encoded) % 4)
        path.write_bytes(struct.pack("<4sIIII", b"glTF", 2, 28 + len(encoded) + len(self.data),
                                     len(encoded), 0x4E4F534A) + encoded +
                         struct.pack("<I4s", len(self.data), b"BIN\0") + self.data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ual1", type=Path)
    parser.add_argument("ual2", type=Path)
    parser.add_argument("mesh2motion_decoded", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ual1-kneeling", type=Path, required=True, help="pinned tosijs UAL1_core.glb")
    parser.add_argument("--unarmed-cross", type=Path,
                        help="Punch_cross_right_2.glb from KinemIQ's CC0 GLB release v1.0")
    args = parser.parse_args()
    if args.unarmed_cross and hashlib.sha256(args.unarmed_cross.read_bytes()).hexdigest() != (
            "e7547ecf36f778480349a69c3808283d2938662606184db834c14290d12dc4e4"):
        raise ValueError(f"Unexpected KinemIQ source file: {args.unarmed_cross}")
    for file, digest in ((args.ual1, UAL1_HASH), (args.ual2, UAL2_HASH),
                         (args.ual1_kneeling, UAL1_KNEELING_HASH)):
        if hashlib.sha256(file.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected Quaternius source file: {file}")
    args.output.mkdir(parents=True, exist_ok=True)
    banks = (
        ("activity-ual1.glb", "Quaternius Universal Animation Library Standard 1.0", UAL1, args.ual1),
        ("activity-ual2.glb", "Quaternius Universal Animation Library 2 Standard", UAL2, args.ual2),
        ("activity-mesh2motion.glb", f"Mesh2Motion {MESH2MOTION_REVISION}", MESH2MOTION, None),
        ("activity-ual1-kneeling.glb", "Quaternius Universal Animation Library 1 (tosijs-3d CC0 redistribution)",
         UAL1_KNEELING, args.ual1_kneeling),
        ("activity-ual2-yes.glb", "Quaternius Universal Animation Library 2 Standard",
         (Clip("Yes", "Yes"),), args.ual2),
    )
    if args.unarmed_cross:
        banks += (
            ("activity-unarmed.glb", "Quaternius Universal Animation Library, retargeted by KinemIQ",
             (Clip("Unarmed Punch", "Punch_cross_right_2", duration_scale=.8),), args.unarmed_cross),
        )
    metadata = {}
    for name, author, clips, common in banks:
        separate = common is None
        paths = [common or args.mesh2motion_decoded / f"{clip.original}.glb" for clip in clips]
        bank = Bank(paths[0])
        for spec, path in zip(clips, paths):
            bank.add(path, spec, separate)
        file = args.output / name
        bank.write(file, author)
        metadata[name] = {"source": author, "license": "CC0-1.0",
                          "sha256": hashlib.sha256(file.read_bytes()).hexdigest(),
                          "clips": {clip["name"]: clip["extras"] for clip in bank.animations}}
    (args.output / "activity-animations.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
