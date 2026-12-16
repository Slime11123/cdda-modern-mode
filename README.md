# CDDA Modern Mode

**An experimental first-person 3D and modern controls experience for Cataclysm: Dark Days Ahead.**

> **AI-generated development:** This project was generated and developed with OpenAI GPT. It is an **independent community project** based on CDDA **0.I-1 (Ito-1)**.

[简体中文](README.zh-CN.md) · [**Download for Windows**](https://github.com/Slime11123/cdda-modern-mode/releases) · [Report an issue](https://github.com/Slime11123/cdda-modern-mode/issues) · [Development notes](docs/DEVELOPMENT_STATUS.md)

---

## Alpha 0.7.0: 3D characters and Advanced Horizons

- **3D player characters:** The Windows x64 package includes the default DeepSeek avatar, converted to VRM 1.0, and the complete set of bundled movement and activity animations. VRM and MMD/PMX model selection is still available under F5.
- **Advanced Horizons:** In F5's graphics settings, enable distant terrain and select **Advanced**. This mode builds lower-detail terrain beyond the loaded map and progressively fills it in. The legacy mode and an off switch are still available.
- **Optional packs:** Double-click **Install-Optional-Assets.cmd** after extraction to download the pinned Photon v1.4 shader pack and UndeadPeople tileset from their maintainers. You can then select them in the game. The game itself launches directly via **cataclysm-tiles.exe**.

[Download Alpha 0.7.0](https://github.com/Slime11123/cdda-modern-mode/releases/tag/alpha0.7.0) · [Release notes](docs/RELEASE_NOTES_alpha0.7.0.md)

## First-person CDDA, with the original survival simulation

Explore CDDA's world in a first-person 3D perspective, or switch back to classic 2D at any time. Modernized WASD movement, mouse aiming and integrated survival menus sit on top of CDDA's original turn-based rules, combat statistics, world generation and save system.

| 3D world | Modern survival experience | Experimental graphics |
| :--- | :--- | :--- |
| Multistorey buildings, furniture, vehicles, sprites and weather | Mouse-first interaction, context wheels, inventory, crafting and HUD | SDL GPU, lighting, dynamic sunlight shadows, reflections and configurable visual quality |

## In-game showcase

| Rainy weather — wet road reflections | Clear weather — sky and sunlight |
| :---: | :---: |
| ![Rain and Photon-style lighting](docs/images/photon-rainy-2026-11-08.png) | ![Clear daylight and outdoor shadows](docs/images/photon-clear-2026-11-08.png) |

**Actual gameplay: third-person 3D**

![Third-person gameplay with the default DeepSeek avatar](docs/images/ingame-gameplay-third-person-2026-12-06.png)

**Modern inventory and nested pockets**

![CDDA Modern Mode inventory equipment and nested pockets screenshot](docs/images/ingame-inventory-modern-ui-2026-12-06.png)

*Actual development screenshots supplied by the developer. Graphics and performance depend on settings and hardware.*

## Default 3D player model and animation credits

- **DeepSeek Whale-tail Maid:** Original Blender model and character by **xxxxxxur**, from [deepseek-blender-model](https://github.com/xxxxxxur/deepseek-blender-model). The game uses a VRM 1.0 adaptation converted by this project, with game-ready skeletal binding, facial expressions, toon materials and secondary-motion setup. The model is separate from the game's code license and is distributed under [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/). See the [model credit and license notice](data/playermodels/DeepSeek/LICENSE.txt).
- **Default selection:** New settings use DeepSeek when the bundled VRM is present. You can still choose the original player sprite or another model in **F5 → Player Model**. Existing selections are preserved. Already published Windows downloads are unchanged.
- **Animation packs (CC0 1.0):** Quaternius [Universal Animation Library Standard](https://quaternius.com/packs/universalanimationlibrary.html) ([download page](https://quaternius.itch.io/universal-animation-library)), [Universal Animation Library 2 Standard](https://quaternius.com/packs/universalanimationlibrary2.html) ([download page](https://quaternius.itch.io/universal-animation-library-2)), and [Mesh2Motion](https://github.com/Mesh2Motion/mesh2motion-app#licenses) ([source assets](https://github.com/Mesh2Motion/mesh2motion-assets)). See [the animation bundle credits](data/playeranimations/README.md).
- **Crossbow reload animation.** [Wildfire Games](https://wildfiregames.com/) created the [0 A.D. infantry crossbowman animation](https://svn.wildfiregames.com/public/ps/trunk/binaries/data/mods/public/art/animation/biped/infantry/crossbowman/). CDDA Modern Mode trims the reload sequence from `attack_ranged.dae`, converts it to glTF and adapts it for upper-body playback on VRM and PMX characters. The [original animation](https://svn.wildfiregames.com/public/ps/trunk/binaries/data/mods/public/art/LICENSE.txt) and the adapted clip are licensed under [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/).

## Latest source development (2026-12-05)

- **Three 3D views:** first-person, overhead and third-person, cycled with F6.
- **VRM player models:** load models from `playermodels/`, with model selection, skeletal animation, expressions and caching. Bundled animation assets cover idle, walking, running, crouching, crouch walking and death.
- **Advanced distance rendering:** ongoing development of Horizons and Cataclysm Iris integration.
- **Controls and graphics:** updates to aiming, shooting, camera controls, vehicle interaction, shader materials and rendering.

- **Player models and animation:** VRM and MMD (PMX) models load from `playermodels/`; shared animations cover locomotion and additional activities.
- **Cataclysm Iris:** resident terrain lighting and camera-frustum filtering run on the GPU; tested with Photon v1.4 on Windows D3D12.
- **World and title screen:** vehicle interactions, furniture and plant rendering, and the live 2D title-screen scenes have been updated.

These are current main-branch development updates. Windows game downloads are available in Releases.

## What's new — Alpha 0.6.2

- **Cataclysm Iris:** private compiler runtime bundled with the game; no separate Python or compiler setup. Use the existing F5 shaderpack settings.
- **Shader cache:** reuse verified DXIL and reflection data without starting Python; local Photon preparation test 16.431 s → 0.256 s (85/85 hits).
- **Rendering fixes:** directional surface skylight, distant atlas seams, F6 camera history, actor lighting and vehicle roof occlusion.
- **Other changes:** live title background loading, menus and 2D vertical movement interactions.

Alpha 0.6.1 is skipped. Read the [full Alpha 0.6.2 release notes](docs/RELEASE_NOTES_alpha0.6.2.md). Experimental pre-release; shaderpack and hardware compatibility are under active development.

## Download and install (Windows x64)

1. Open [GitHub Releases](https://github.com/Slime11123/cdda-modern-mode/releases) and download the newest **Windows-x64 ZIP**.
2. **Extract the complete ZIP** to a new writable folder. Keep the included DLLs and `data/`, `gfx/`, `lang/` and `config/` directories together.
3. **Double-click `cataclysm-tiles.exe`**.
4. Press **F5** (or **F6** in 2D) to change 2D/3D, graphics, controls and HUD. In the 3D world **F6** switches camera views. Back up your `user/` saves and settings before upgrading.

A fresh install uses a larger, readable Windows 3D UI. Existing font, terminal-size and scaling preferences are preserved.

## Controls

| Input | Purpose |
| :--- | :--- |
| **W / A / S / D** | Move (modern 2D/3D modes) |
| **Mouse** | Look, point and aim |
| **E** | Interact or choose a context direction; ladders and climbable pipes |
| **Q** | Quick action wheel |
| **Tab** | Open or close the integrated survival menu |
| **Z (3D)** | Crouch |
| **F5** | Unified display and control settings |
| **F6 (3D world)** | Switch 3D camera views; **F6 opens settings in 2D** |
| **Wheel / middle drag (god view)** | Zoom the overhead camera / turn its azimuth around the player |
| **Right click (god view)** | Open the same dropdown the modern 2D mode uses on the tile under the cursor |

Game logic and many complex actions still use native CDDA validation and menus. Key bindings may be customized.

## Recommended visual resources

**Photon Shaders v1.4 (recommended; locally tested version, `photon_v1.4.zip`):** [Download from the author's Modrinth page](https://modrinth.com/shader/photon-shader/version/v1.4) · [Photon source](https://github.com/sixthsurge/photon). You can put a separately downloaded shader ZIP in `shaderpacks/` and select it using the F5 shaderpack settings. Cataclysm Iris adapts shaderpacks, with multi-pass rendering compatibility under active development.

**UndeadPeople tileset (recommended for detailed sprite artwork):** [Xenikos/UndeadPeopleTileset](https://github.com/Xenikos/UndeadPeopleTileset). Install it separately under `gfx/` and select it in the game's graphics options. Compatibility varies with tileset versions.

Third-party authors retain their own rights and license conditions. Download these resources separately from their authors.

## Status, development and licenses

**Alpha — work in progress.** Real-world gameplay, FPS on diverse GPUs, shaderpack versions, vehicle interiors, complex buildings, mods and old save migration have not all been exhaustively verified.

- [Alpha 0.4.0 release notes](docs/RELEASE_NOTES_alpha0.4.0.md) · [Alpha 0.3.2 release notes](docs/RELEASE_NOTES_alpha0.3.2.md) · [Alpha 0.3.1 release notes](docs/RELEASE_NOTES_alpha0.3.1.md) · [Shaderpack compatibility](docs/MC_SHADERPACK_COMPATIBILITY.md) · [3D progress](docs/FP3D_PROGRESS.md)
- [Development status](docs/DEVELOPMENT_STATUS.md) · [Modern controls](docs/FP3D_0I1_MODERN_CONTROLS.md) · [Attribution](docs/ATTRIBUTION.md)
- Developers: Windows, CMake, SDL3 Tiles (SDL 3.4+), SDL GPU; enable `TILES=ON` and `ENABLE_FP3D=ON`. See [CMake compiling guide](doc/c++/COMPILING-CMAKE.md).

CDDA is developed by its original community: [CleverRaven/Cataclysm-DDA](https://github.com/CleverRaven/Cataclysm-DDA). Main upstream material is under **CC BY-SA 3.0**; bundled fonts, runtime libraries and some assets have separate licenses. Respect the notices in [LICENSE.txt](LICENSE.txt) and [ATTRIBUTION.md](docs/ATTRIBUTION.md).

### Source code attribution

If you quote, reuse, or adapt code developed for CDDA Modern Mode, please credit the project and include a link to this repository in your README, credits, or accompanying documentation. When practical, link to the specific file or commit you used so others can find the source.

Suggested credit: **Source: [CDDA Modern Mode (Slime11123 and contributors)](https://github.com/Slime11123/cdda-modern-mode).**

Keep applicable copyright, license, and upstream CDDA attribution notices. If you distribute modified code, describe your changes and follow the license that applies to the files you used, including ShareAlike where applicable. This attribution guidance does not add restrictions beyond the applicable licenses.

---

**CDDA Modern Mode — an independent community development project.**
