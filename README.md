# CDDA Modern Mode

**An experimental first-person 3D and modern controls experience for Cataclysm: Dark Days Ahead.**

> **Original game** · Whales created Cataclysm. The [CDDA contributors](UPSTREAM_AUTHORS.txt) developed [Cataclysm: Dark Days Ahead 0.I-1](https://github.com/CleverRaven/Cataclysm-DDA/tree/7b2efa5cea38e4d4d97dd0e63b28b9148623da59) ([CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/)). See the [original notices](UPSTREAM_LICENSE.txt).
>
> **Unofficial adaptation** · Slime11123 used OpenAI GPT to generate and develop Modern Mode changes, including 3D rendering, modern controls, real-time gameplay and multiplayer. [Changes and credits](docs/ATTRIBUTION.md)

[简体中文](README.zh-CN.md) · [**Download for Windows**](https://github.com/Slime11123/cdda-modern-mode/releases/tag/a0.9.1) · [Report an issue](https://github.com/Slime11123/cdda-modern-mode/issues) · [Development notes](docs/DEVELOPMENT_STATUS.md)

<p>
  <a href="https://github.com/Slime11123"><img src="https://avatars.githubusercontent.com/u/129589841?v=4" alt="Slime11123" width="48" height="48" align="middle"></a>
  &nbsp; <strong><a href="https://github.com/Slime11123">Slime11123</a></strong> · Creator and lead developer of Modern Mode
</p>

Modern Mode is a personal project I work on for fun in my spare time. There’s still a lot I’d like to improve, so thank you for your patience and for giving it a try! If you run into a problem or have an idea, I’d love to hear from you.

---

## a0.9.1 · Creature animations, spell effects and real-time pacing

Real-time 2D and 3D views now show special attacks, creature deaths, corpse revivals and evolution. Magiclysm adds spell trails, impact effects and number-key shortcuts.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.9.1/CDDA-Modern-Mode-a0.9.1-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.9.1.md)

## a0.9.0 · Creature attack animations, multiplayer interactions and vehicle fixes

In real-time 2D and 3D views, creatures swing, bite or charge in time with melee warnings. UndeadPeople, UltiCa, AltiCa and ChibiUltica support separate toggles for attacks, walking and knockdowns. Text fallbacks remain still.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.9.0/CDDA-Modern-Mode-a0.9.0-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.9.0.md)

## 0.8.9 · Real-time spellcasting, mod management and survival actions

With Magiclysm enabled, open the spell page from the survival menu or Quick Actions. Search and favorite learned spells and equipment abilities, preview range and affected tiles, and track mana on the HUD.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/0.8.9/CDDA-Modern-Mode-0.8.9-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_0.8.9.md)

## a0.8.8-1 · Windows long paths and multiplayer joining

Fixed failures to read JSON files such as recipes in deeply nested Windows installations. Guests now get a specific explanation when they cannot join a room.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.8-1/CDDA-Modern-Mode-a0.8.8-1-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.8-1.md)

## a0.8.8 · Monster attack warnings, multiplayer visuals and pickup settings

In real-time mode, monsters signal attacks before they land. You can move during the windup. The game rechecks the original target so a newcomer stepping into the same tile does not inherit the attack.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.8/CDDA-Modern-Mode-a0.8.8-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.8.md)

## a0.8.7 · Reach weapons, curtain peeking and multiplayer NPC dialogue

- **Reach weapons** — In real time, left-click for a close attack or hold right mouse and tap or hold left mouse to thrust. In turn-based first- and third-person views, right-click to aim, left-click to thrust, and right-click again or press Esc to cancel. The reticle indicates range and obstructions. Hit feedback goes to the attacker.

The host pays for AI requests. Guest dialogue and the game context selected by the host go to the host’s API provider. Under **F5 → API Settings**, disable “Multiplayer: allow AI dialogue near guests” to turn off guest free dialogue and limit autonomous chatter to the host’s area. Standard NPC dialogue remains available.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.7/CDDA-Modern-Mode-a0.8.7-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.7.md)

## a0.8.6 · Melee wheel, attack warnings and inventory controls

- **Melee** — Use the middle mouse button to open the wheel when multiple techniques are available. Select a block and hold the left mouse button to guard. Each player chooses independently. The host validates the choice against the character and weapon.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.6/CDDA-Modern-Mode-a0.8.6-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.6.md)

## a0.8.5 · Nearby creatures, vehicle status and multiplayer interactions

- **Nearby creatures** — The list shows direction, health and attitude. Selecting a creature marks its position and moves the sidebar away from it.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.5/CDDA-Modern-Mode-a0.8.5-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.5.md)

## a0.8.4 · Gun modifications, vehicle workbench and real-time combat

- **Equipment** — Select compatible attachments by slot, review weapon stats and installation risks, then confirm with Done. Click a vehicle tile to inspect parts and durability.

[Download Windows x64 with Iris](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.4/CDDA-Modern-Mode-a0.8.4-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.4.md)

## a0.8.3 · Multiplayer guest controls and interactions

Guests can use their own bindings, open the pause menu with Esc, drag items between nearby containers, choose crafting alternatives, and start or resume construction. This release also expands supported opening missions, companion orders, targeted bionics, and visible storeys in 3D.

[Download the Windows x64 Iris ZIP](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.3/CDDA-Modern-Mode-a0.8.3-Windows-x64-Iris.zip) · [a0.8.3 release notes](docs/RELEASE_NOTES_a0.8.3.md)

## a0.8.2 · Custom HUD, real-time settings and multiplayer interactions

Move and resize HUD panels under **F5 → Interface**, place items on adjacent tiles and adjust interaction speed in existing real-time worlds. Guests can walk up to ATMs and exercise equipment. Personal feedback now goes to the intended player.

New installs start in **2D with modern controls**. Press **F5**, select **3D** and apply. Existing preferences are preserved.

### Features in the a0.8 series

- **Modern real-time worlds.** Enable Modern realtime mode when creating a world. Choose the real minutes per game day and whether to keep inventory on death. Time advances as you move, craft, rest or drive. Classic turn-based play remains the default.
- **Multiplayer.** Save your name in Multiplayer and choose LAN or Direct IP. The host selects a modern real-time save. Guests can create or resume characters, explore together, share crafting work and ride or drive vehicles. The host saves the world and characters.
- **Optional AI dialogue.** Configure your own provider under F5 → API Settings. Toggle free conversation, nearby NPC chatter and social effects separately. Enabling this feature sends dialogue and selected game context to the provider.

**Other changes** include 315 held models covering 339 item IDs, new animations, monster hit feedback, connection statistics, splitting crafted liquids between vehicle tanks and per-profile shader pack selection.

> Experimental Windows x64 build. Rooms allow 10 players including the host. Four players have been tested on one PC. Separate devices and full rooms remain unverified. EOS room codes are disabled in this package. Direct traffic is unencrypted. Play with trusted peers.

[Download for Windows x64](https://github.com/Slime11123/cdda-modern-mode/releases/tag/a0.8.2-r1) · [Release notes](docs/RELEASE_NOTES_a0.8.2.md) · [Multiplayer guide](doc/MULTIPLAYER_PROVIDERS.md)

## Earlier release · Alpha 0.7.0 · 3D characters and Advanced Horizons

- **3D player characters:** The Windows x64 package includes the default DeepSeek avatar, converted to VRM 1.0, and the complete set of bundled movement and activity animations. VRM and MMD/PMX model selection is still available under F5.
- **Advanced Horizons:** In F5's graphics settings, enable distant terrain and select **Advanced**. This mode builds lower-detail terrain beyond the loaded map and progressively fills it in. The legacy mode and an off switch are still available.
- **Optional packs:** Double-click **Install-Optional-Assets.cmd** after extraction to download the pinned Photon v1.4 shader pack and UndeadPeople tileset from their maintainers. You can then select them in the game. The game itself launches directly via **cataclysm-tiles.exe**.

[Download Alpha 0.7.0](https://github.com/Slime11123/cdda-modern-mode/releases/tag/alpha0.7.0) · [Release notes](docs/RELEASE_NOTES_alpha0.7.0.md)

## Explore CDDA in 3D

Explore CDDA's world in a first-person 3D perspective, or switch back to classic 2D at any time. WASD movement, mouse aiming and the survival menu work in classic turn-based and modern real-time worlds.

In every 3D camera view, monsters briefly show the active tileset's `animation_hit` sprite when they take damage, if the tileset provides it. This works in both turn-based and realtime play.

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
- **Default selection:** New settings use DeepSeek when the bundled VRM is present. You can still choose the original player sprite or another model in **F5 → Player Model**. Existing selections are preserved.
- **Animation packs (CC0 1.0):** Quaternius [Universal Animation Library Standard](https://quaternius.com/packs/universalanimationlibrary.html) ([download page](https://quaternius.itch.io/universal-animation-library)), [Universal Animation Library 2 Standard](https://quaternius.com/packs/universalanimationlibrary2.html) ([download page](https://quaternius.itch.io/universal-animation-library-2)), and [Mesh2Motion](https://github.com/Mesh2Motion/mesh2motion-app#licenses) ([source assets](https://github.com/Mesh2Motion/mesh2motion-assets)). See [the animation bundle credits](data/playeranimations/README.md).
- **Crossbow reload animation.** [Wildfire Games](https://wildfiregames.com/) created the [0 A.D. infantry crossbowman animation](https://svn.wildfiregames.com/public/ps/trunk/binaries/data/mods/public/art/animation/biped/infantry/crossbowman/). CDDA Modern Mode trims the reload sequence from `attack_ranged.dae`, converts it to glTF and adapts it for upper-body playback on VRM and PMX characters. The [original animation](https://svn.wildfiregames.com/public/ps/trunk/binaries/data/mods/public/art/LICENSE.txt) and the adapted clip are licensed under [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/).

## Earlier release · Alpha 0.6.2

- **Cataclysm Iris:** private compiler runtime bundled with the game; no separate Python or compiler setup. Use the existing F5 shaderpack settings.
- **Shader cache:** reuse verified DXIL and reflection data without starting Python; local Photon preparation test 16.431 s → 0.256 s (85/85 hits).
- **Rendering fixes:** directional surface skylight, distant atlas seams, F6 camera history, actor lighting and vehicle roof occlusion.
- **Other changes:** live title background loading, menus and 2D vertical movement interactions.

Alpha 0.6.1 is skipped. Read the [full Alpha 0.6.2 release notes](docs/RELEASE_NOTES_alpha0.6.2.md). Experimental pre-release; shaderpack and hardware compatibility are under active development.

## Download and install (Windows x64)

1. Open [GitHub Releases](https://github.com/Slime11123/cdda-modern-mode/releases) and download the newest **Windows-x64 ZIP**.
2. **Extract the complete ZIP** to a new writable folder. Keep the included DLLs and `data/`, `gfx/`, `lang/`, `playeranimations/`, `playermodels/` directories together. Keep the included `iris/` directory beside the EXE. Select an installed shader pack in F5 to compile it automatically.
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
| **R (modern controls)** | With a ranged weapon equipped, tap to reload automatically or hold to choose ammunition from your inventory. Click to confirm or press Esc to cancel. |
| **Tab** | Open or close the integrated survival menu |
| **Z (3D)** | Crouch |
| **F5** | Unified display and control settings |
| **F6 (3D world)** | Cycle first-person, overhead and third-person views. **F6 opens settings in 2D** |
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

Suggested credit for the adaptation · [Cataclysm: Dark Days Ahead](https://github.com/CleverRaven/Cataclysm-DDA) by Whales and the [CDDA contributors](UPSTREAM_AUTHORS.txt), adapted by Slime11123 and contributors as [CDDA Modern Mode](https://github.com/Slime11123/cdda-modern-mode). [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/) applies to the adapted CDDA material. See [separate notices](docs/ATTRIBUTION.md) for other components.

Keep applicable copyright, license, and upstream CDDA attribution notices. If you distribute modified code, describe your changes and follow the license that applies to the files you used, including ShareAlike where applicable. This attribution guidance does not add restrictions beyond the applicable licenses.

---

**CDDA Modern Mode — an independent community development project.**
