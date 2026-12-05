# Player animation assets

`player-actions.glb` contains six clips derived from the Godot export of Quaternius Universal Animation Library Standard 1.0. The source and derivatives are distributed under CC0 1.0. See `Quaternius-CC0.txt` and the [publisher's asset page](https://quaternius.com/packs/universalanimationlibrary.html).

| Player action | Source clip |
| --- | --- |
| Idle | `Idle_Loop` |
| Walk | `Walk_Loop` |
| Run | `Sprint_Loop` |
| Crouch Idle | `Crouch_Idle_Loop` |
| Crouch Walk | `Crouch_Fwd_Loop` |
| Death | `Death01` |

The game bundle keeps the source rig and rotation keyframes, and preserves hips height with horizontal hips translation fixed at the rest position. It contains no mannequin mesh and has no external dependencies. The build-time packer is `tools/fp3d_pack_vrm_animations.py`.

The three `activity-*.glb` files add 33 shared clips for VRM and PMX. Each file keeps its own source rig so the game can retarget it to the selected player model. The files contain only animation and rest poses.

| Bundle | Source | License notice |
| --- | --- | --- |
| `activity-ual1.glb` | [Quaternius Universal Animation Library Standard 1.0](https://quaternius.com/packs/universalanimationlibrary.html) | `Quaternius-CC0.txt` |
| `activity-ual2.glb` | [Quaternius Universal Animation Library 2 Standard](https://quaternius.com/packs/universalanimationlibrary2.html) | `Quaternius-UAL2-CC0.txt` |
| `activity-mesh2motion.glb` | [Mesh2Motion at 342da14](https://github.com/Mesh2Motion/mesh2motion-app/tree/342da14956893dab0d2a4687588c2ce09f423e01) | `Mesh2Motion-CC0.md` |

`activity-animations.json` records each clip's origin, duration, loop mode and timing adjustments. The developer scripts `tools/fp3d_pack_activity_animations.py` and `tools/fp3d_decode_animation_buffers.mjs` prepare these files ahead of time. The game reads the GLBs directly from its `playeranimations` directory with no runtime tools or downloads.
