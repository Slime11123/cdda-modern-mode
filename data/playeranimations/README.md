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
