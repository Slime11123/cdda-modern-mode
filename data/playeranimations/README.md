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

The eight `activity-*.glb` files add 52 shared clips for VRM and PMX. Each file keeps its own source rig so the game can retarget it to the selected player model. The files contain only animation and rest poses.

| Bundle | Source | License notice |
| --- | --- | --- |
| `activity-ual1.glb` | [Quaternius Universal Animation Library Standard 1.0](https://quaternius.com/packs/universalanimationlibrary.html) | `Quaternius-CC0.txt` |
| `activity-ual2.glb` | [Quaternius Universal Animation Library 2 Standard](https://quaternius.com/packs/universalanimationlibrary2.html) | `Quaternius-UAL2-CC0.txt` |
| `activity-mesh2motion.glb` | [Mesh2Motion at 342da14](https://github.com/Mesh2Motion/mesh2motion-app/tree/342da14956893dab0d2a4687588c2ce09f423e01) | `Mesh2Motion-CC0.md` |
| `activity-ual1-kneeling.glb` | Quaternius UAL 1 `PickUp_Kneeling`, from the [tosijs-3d CC0 redistribution](https://3d.tosijs.net/acknowledgements/) | `Quaternius-CC0.txt` |
| `activity-ual2-yes.glb` | Quaternius UAL 2 Standard `Yes` one-shot | `Quaternius-UAL2-CC0.txt` |
| `activity-unarmed.glb` | Quaternius `Punch_cross_right_2`, retargeted and released by [KinemIQ](https://github.com/Kinemiq/free-game-animations/releases/tag/v1.0) | CC0-1.0 |
| `activity-everyday.glb` | [Quaternius UAL 1/2 full in-place GLBs](https://github.com/tilakpatell/tilakverse-assets/tree/85064399bbdacc0e8cc50807179490314bc4ff1c/quaternius); dedicated throw, bandage and fishing clips, and adapted everyday gestures | CC0-1.0 |
| `activity-kaykit-melee.glb` | [KayKit Character Animations Free 1.1](https://kaylousberg.itch.io/kaykit-character-animations); 1H stab, 1H chop, and 2H stab | `KayKit-CC0.txt` |

Low pickup uses the full-body `PickUp_Kneeling` clip; high pickup remains `PickUp_Table`.
A successful manual door opening or closing plays the UAL 1 `Interact` upper-body clip.

`activity-animations.json` records each clip's origin, duration, loop mode and timing adjustments. The developer scripts `tools/fp3d_pack_activity_animations.py` and `tools/fp3d_decode_animation_buffers.mjs` prepare these files ahead of time. The game reads the GLBs directly from its `playeranimations` directory with no runtime tools or downloads.
