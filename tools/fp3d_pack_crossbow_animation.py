#!/usr/bin/env python3
"""Extract only the infantry reload from Wildfire Games' 0 A.D. COLLADA file."""
import argparse
import hashlib
import math
from pathlib import Path
import xml.etree.ElementTree as ET

from fp3d_pack_activity_animations import Bank

SOURCE = ("https://svn.wildfiregames.com/public/ps/trunk/binaries/data/mods/public/"
          "art/animation/biped/infantry/crossbowman/attack_ranged.dae")
SHA256 = "46f8a7101beb82c1955d2fa692734d1770dcd8d7d85940c8b794d3a8494e779b"
LICENSE = "CC-BY-SA-3.0"
# Sample indices start at zero. Stop before the raised pose and attack event.
END = 65
ROLES = {"hip": "hips", "spine": "spine.001", "spine1": "spine.002",
         "chest": "spine.003", "neck": "neck", "head": "head"}
for side in ("L", "R"):
    for bone, role in (("shoulder", "shoulder"), ("arm", "upper_arm"),
                       ("forearm", "forearm"), ("hand", "hand"), ("finger", "f_middle.01"),
                       ("thigh", "thigh"), ("leg", "shin"), ("foot", "foot")):
        ROLES[f"{bone}_{side}"] = f"{role}.{side}"


def rotation(m):
    """Convert the orthogonal part of a row-major COLLADA matrix to glTF xyzw."""
    trace = m[0] + m[5] + m[10]
    if trace > 0:
        q = [m[9] - m[6], m[2] - m[8], m[4] - m[1], 1 + trace]
    else:
        i = max(range(3), key=lambda j: m[5*j])
        j, k = (i + 1) % 3, (i + 2) % 3
        q = [0, 0, 0, m[4*k+j] - m[4*j+k]]
        q[i] = 1 + 2*m[5*i] - trace
        q[j] = m[4*j+i] + m[4*i+j]
        q[k] = m[4*k+i] + m[4*i+k]
    length = math.hypot(*q)
    return [x / length for x in q]


def compose(a, b):
    x, y, z, w = a
    i, j, k, r = b
    return [w*i+x*r+y*k-z*j, w*j+y*r+z*i-x*k, w*k+z*r+x*j-y*i, w*r-x*i-y*j-z*k]


class CrossbowBank(Bank):
    def __init__(self, data):
        if hashlib.sha256(data).hexdigest() != SHA256:
            raise ValueError("Unexpected 0 A.D. source revision")
        root = ET.fromstring(data)
        for element in root.iter():
            element.tag = element.tag.split("}")[-1]
        # Keep rest transforms so the runtime can retarget the same clip to both rigs.
        half = math.sqrt(.5)
        self.init_rig([dict(name="Z-up", rotation=[-half, 0, 0, half])], [0])
        indices = {}

        def add_bone(node, parent):
            name = node.get("name")
            if name not in ROLES:
                return
            index = indices[name] = len(self.rig)
            m = list(map(float, node.findtext("matrix").split()))
            self.rig[parent].setdefault("children", []).append(index)
            self.rig.append(dict(name="DEF-" + ROLES[name], rotation=rotation(m),
                                 translation=[v * .45 for v in m[3:12:4]]))
            for child in node.findall("node"):
                add_bone(child, index)

        add_bone(root.find('.//visual_scene//node[@name="hip"]'), 0)
        tracks = {}
        for animation in root.findall(".//animation"):
            channel = animation.find("channel")
            if channel is None:
                continue
            bone, _, path = channel.get("target").partition("/")
            name = bone.removeprefix("Biped_")
            if name not in indices or path != "transform":
                continue
            times, values = animation.findall(".//float_array")
            if int(times.get("count")) != 101 or int(values.get("count")) != 101 * 16:
                raise ValueError("Unexpected sampling")
            values = list(map(float, values.text.split()))
            tracks[name] = [rotation(values[i:i+16]) for i in range(0, 16*(END+1), 16)]
        if tracks.keys() != ROLES.keys():
            raise ValueError("Incomplete source rig")

        # The upper-body mask excludes hips and lower spine. Preserve their turn
        # in the chest while leaving movement and feet under locomotion control.
        base = compose(self.rig[indices["hip"]]["rotation"], self.rig[indices["spine"]]["rotation"])
        inverse = [-base[0], -base[1], -base[2], base[3]]
        for i in range(END+1):
            turn = compose(tracks["hip"][i], tracks["spine"][i])
            tracks["spine1"][i] = compose(compose(inverse, turn), tracks["spine1"][i])
        time = self.accessor("SCALAR", [(i / 30,) for i in range(END+1)])
        samplers, channels = [], []
        for name, node in indices.items():
            keys = tracks[name]
            if name in ("hip", "spine"):
                keys = [self.rig[node]["rotation"]] * len(keys)
            for i in range(1, len(keys)):
                if sum(a*b for a, b in zip(keys[i-1], keys[i])) < 0:
                    keys[i] = [-x for x in keys[i]]
            channels.append(dict(sampler=len(samplers), target=dict(node=node, path="rotation")))
            if any(abs(math.hypot(*key) - 1) > 1e-5 for key in keys):
                raise ValueError(f"Invalid rotation for {name}")
            samplers.append(dict(input=time, output=self.accessor("VEC4", keys)))
        self.animations.append(dict(name="Crossbow Reload", channels=channels, samplers=samplers,
                                    extras=dict(sourceFile=SOURCE, sourceSHA256=SHA256, loops=False,
                                                sourceRange=[0, END / 30], duration=END / 30)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dae", type=Path, help=SOURCE)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1]
                        / "data/playeranimations/activity-crossbow.glb")
    args = parser.parse_args()
    bank = CrossbowBank(args.dae.read_bytes())
    bank.write(args.out, "0 A.D. infantry crossbowman by Wildfire Games (https://wildfiregames.com/). "
               "Trimmed and adapted for upper-body playback. https://creativecommons.org/licenses/by-sa/3.0/",
               LICENSE)
    print(args.out.name, hashlib.sha256(args.out.read_bytes()).hexdigest())
