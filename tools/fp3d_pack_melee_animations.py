#!/usr/bin/env python3
"""Pack three in-place melee motions from KayKit Character Animations Free 1.1.

Use the Rig_Medium_CombatMelee.glb exported by Kay Lousberg (CC0); the exact
checksum is from the public ashfall-arena redistribution at a6c2d4d.
"""

import argparse
import hashlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fp3d_pack_activity_animations import Bank, Clip, skeleton

SOURCE_HASH = "c55e6ec1c79e83ae21d46fe1cd921c1b64be8b9a524a24517e51c6ba99231459"
SOURCE_NAME = "Rig_Medium_CombatMelee.glb"
AUTHOR = "Kay Lousberg - KayKit Character Animations Free 1.1 (CC0)"
OUTPUT = "activity-kaykit-melee.glb"


def kaykit_skeleton(document):
    nodes, roots, indices = skeleton(document)
    aliases = {
        "root": "DEF-kay-root", "hips": "DEF-hips", "spine": "DEF-spine.001",
        "chest": "DEF-spine.002", "head": "DEF-head",
    }
    for side in ("l", "r"):
        for source, dest in {
            "upperarm": "upper_arm", "lowerarm": "forearm", "wrist": "kay-wrist",
            "hand": "hand", "upperleg": "thigh", "lowerleg": "shin",
            "foot": "foot", "toes": "toe",
        }.items():
            aliases[f"{source}.{side}"] = f"DEF-{dest}.{side.upper()}"
    for node in nodes:
        node["name"] = aliases.get(node["name"], node["name"])
    return nodes, roots, indices


def write_bank(source, out):
    if hashlib.sha256(source.read_bytes()).hexdigest() != SOURCE_HASH:
        raise ValueError("Unexpected KayKit Rig_Medium_CombatMelee.glb")
    bank = Bank(source, read_skeleton=kaykit_skeleton)
    for spec in (
        Clip("Melee Stab", "Melee_1H_Attack_Stab", duration_scale=.57),
        Clip("Melee Blunt", "Melee_1H_Attack_Chop", duration_scale=.81),
        Clip("Melee Thrust", "Melee_2H_Attack_Stab", duration_scale=.63),
    ):
        # Rotation only keeps the CDDA simulation's avatar tile authoritative.
        bank.add(source, spec, keep_hips_height=False)
        bank.animations[-1]["extras"]["sourceFile"] = SOURCE_NAME
    out.mkdir(parents=True, exist_ok=True)
    dest = out / OUTPUT
    bank.write(dest, AUTHOR)
    return {
        "source": AUTHOR, "license": "CC0-1.0",
        "sha256": hashlib.sha256(dest.read_bytes()).hexdigest(),
        "clips": {item["name"]: item["extras"] for item in bank.animations},
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(json.dumps(write_bank(args.source, args.output), indent=2))
