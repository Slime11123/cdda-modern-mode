"""Build the optional upper-body banks using the existing retargeting packer."""
from pathlib import Path
from fp3d_pack_activity_animations import Bank, Clip, MESH2MOTION_REVISION
import hashlib
import json

base = Path(__file__).resolve().parents[1]
workspace = base.parent
out = base / "data/playeranimations"
rifle = workspace / ".tmp/p33-mesh2motion-decoded"
ual1 = workspace / ".tmp/vrm-p09-quaternius/AnimationLibrary_Godot_Standard.glb"
ual2 = workspace / "qa/extended-actions-20261206/ual2-api"
banks = [
    ("sidearm", ual1, "Quaternius UAL 1 Standard", [
        Clip("Sidearm Idle", "Pistol_Idle_Loop", True)]),
    ("long", rifle, "Mesh2Motion " + MESH2MOTION_REVISION, [
        Clip("Long Idle", "rifle-idle", True),
        Clip("Long Fire", "rifle-fire"),
        Clip("Long Reload", "rifle-reload"),
        # Mesh2Motion has no separate raised idle. Loop the raised stance.
        Clip("Long Aim", "rifle-fire", True, .18, .23, duration_scale=20)]),
    ("archery", ual2, "Quaternius UAL 2", [
        Clip("Bow Aim", "Bow_Aim_Neutral", True),
        Clip("Bow Release", "Bow_Shoot"),
        Clip("Bow Ready", "Bow_Notch"),
        Clip("Bow Low", "Bow_Aim_Down", True)])
]
manifest = {}
for key, source, author, clips in banks:
    files = [source / (c.original + ".glb") if source.is_dir() else source for c in clips]
    bank = Bank(files[0])
    for f, spec in zip(files, clips):
        bank.add(f, spec, separate=source.is_dir())
    dest = out / ("activity-" + key + ".glb")
    bank.write(dest, author)
    manifest[dest.name] = dict(source=author, license="CC0-1.0",
                               sha256=hashlib.sha256(dest.read_bytes()).hexdigest(),
                               clips={a['name']:a['extras'] for a in bank.animations})
    print(dest.name, manifest[dest.name]["sha256"], [round(a['extras']['duration'],3) for a in bank.animations])
(out / "held-animations.json").write_text(json.dumps(manifest, indent=2)+"\n",encoding="utf8")
