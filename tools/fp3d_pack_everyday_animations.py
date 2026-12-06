#!/usr/bin/env python3
"""Pack the additional player gestures from two checksum-pinned UAL source GLBs.

The sources are Quaternius CC0 Universal Animation Library 1 and 2 (full,
in-place), redistributed in tilakpatell/tilakverse-assets at 85064399.
Only skeletons and animation tracks are emitted, with no mesh or textures.
"""

import argparse
import hashlib
import json
from pathlib import Path
import sys

# The bundled Windows Python isolates its import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from fp3d_pack_activity_animations import Bank, Clip


SOURCE_HASHES = (
    "d1cb4537efa4c06a953ca951e5935062f88c2580ac68e45045592d587bddb43d",
    "ad3ae049c7d3d4846133b59dba6218fdabebe05d3aec646caef6665f6c540684",
)

# The final six substitute matching gestures when the libraries don't supply
# the literal action (e.g., lighter/lockpick use small precise hand motions).
CLIPS = (
    (1, Clip("Throw Item", "OverhandThrow", duration_scale=.76)),
    (0, Clip("Put Down Low", "PickUp_Kneeling", reverse=True, duration_scale=.83)),
    (0, Clip("Put Down High", "PickUp_Table", reverse=True)),
    (0, Clip("Equip", "Counter_Show", start=.45, end=1.65, duration_scale=.65)),
    (0, Clip("Unequip", "Counter_Show", start=.45, end=1.65, reverse=True, duration_scale=.65)),
    (0, Clip("Wield", "Sword_Enter", duration_scale=.63)),
    (0, Clip("Read", "Counter_Show", True, 1.38, 2.85, duration_scale=1.65)),
    (1, Clip("Bandage", "Bandage_Loop", True, duration_scale=1.5)),
    (1, Clip("Lockpick", "Chest_Open", True, .2, .62, duration_scale=2.2)),
    (1, Clip("Fish", "Fish_Cast_Idle_Loop", True)),
    (1, Clip("Start Fire", "Farm_PlantSeed", True, .76, 1.83, duration_scale=1.35)),
    (1, Clip("Wash", "Bandage_Loop", True, reverse=True, duration_scale=.88)),
    (0, Clip("Pry", "Push_Loop", True, reverse=True, duration_scale=.75)),
)
AUTHOR = "Quaternius Universal Animation Libraries 1 and 2 (CC0 full sources)"
FILENAME = "activity-everyday.glb"


def write_bundle(ual1, ual2, directory):
    paths = ual1, ual2
    for path, digest in zip(paths, SOURCE_HASHES):
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected Quaternius source: {path}")
    directory.mkdir(parents=True, exist_ok=True)
    bank = Bank(ual1)
    for source, clip in CLIPS:
        bank.add(paths[source], clip)
        bank.animations[-1]["extras"]["sourceFile"] = ("UAL1.glb", "UAL2.glb")[source]
    dest = directory / FILENAME
    bank.write(dest, AUTHOR)
    return {
        "source": AUTHOR,
        "license": "CC0-1.0",
        "sha256": hashlib.sha256(dest.read_bytes()).hexdigest(),
        "clips": {item["name"]: item["extras"] for item in bank.animations},
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ual1", type=Path)
    parser.add_argument("ual2", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(json.dumps(write_bundle(args.ual1, args.ual2, args.output), indent=2))
