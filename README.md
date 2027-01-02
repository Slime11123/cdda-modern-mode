# CDDA Modern Mode

[简体中文](README.zh-CN.md) · [**Download for Windows x64**](https://github.com/Slime11123/cdda-modern-mode/releases) · [Report an issue](https://github.com/Slime11123/cdda-modern-mode/issues)

Scavenge for supplies, build a shelter and repair vehicles in *Cataclysm: Dark Days Ahead*. Search a room in first person, switch to an overhead view to plan your escape, or bring friends along to keep watch and manage supplies while you drive.

> Whales created Cataclysm. The [CDDA contributors](UPSTREAM_AUTHORS.txt) developed [Cataclysm: Dark Days Ahead](https://github.com/CleverRaven/Cataclysm-DDA/tree/7b2efa5cea38e4d4d97dd0e63b28b9148623da59). [Slime11123](https://github.com/Slime11123) developed this unofficial adaptation with coding assistance from OpenAI GPT. The original game and applicable adaptations use [CC BY-SA](https://creativecommons.org/licenses/by-sa/3.0/). [Original notices](UPSTREAM_LICENSE.txt) · [Project credits](docs/ATTRIBUTION.md)

<p>
  <a href="https://github.com/Slime11123"><img src="https://avatars.githubusercontent.com/u/129589841?v=4" alt="Slime11123" width="48" height="48" align="middle"></a>
  &nbsp; <strong><a href="https://github.com/Slime11123">Slime11123</a></strong> · Creator and lead developer of Modern Mode
</p>

Modern Mode is a personal project I work on for fun in my spare time. There’s still a lot I’d like to improve, so thank you for your patience and for giving it a try! If you run into a problem or have an idea, I’d love to hear from you.

![Exploring the world in third person](docs/images/ingame-gameplay-third-person-2026-12-06.png)

## Choose how to play

- **Classic turn-based play** is the default. Actions cost time, but you can pause on your turn to study your surroundings, plan a route and review your gear.
- **Modern real-time play** is available when creating a world. Creatures keep moving even when you stand still. Watch for attack warnings and dodge before a hit lands. Find a safe spot before crafting or taking items apart.
- **Camera views** work independently of the time mode. Press **F5** to choose 2D or 3D and adjust controls and the HUD. In a 3D world, press **F6** to cycle through first-person, overhead and third-person views.
- **Survival management** starts with **Tab**. Check your condition, manage equipment and pockets, search recipes or plan construction. With Magiclysm enabled, you can also manage spells here.

## Install and launch

1. Open [GitHub Releases](https://github.com/Slime11123/cdda-modern-mode/releases) and download the asset ending in `Windows-x64-Iris.zip`. The automatic `Source code` archives contain only the source.
2. **Extract the entire ZIP into a new writable folder.** Keep all DLLs and subfolders, including `iris/`. Before upgrading, back up the `user/` folder from your existing installation to preserve saves and settings.
3. Double-click **`cataclysm-tiles.exe`** in the extracted folder. No separate launcher, Python installation or shader compiler is required.

## Modern controls

| Input | Action |
| --- | --- |
| **W / A / S / D** | Move |
| **Mouse** | Look, aim and select targets |
| **E** | Interact, choose a direction or climb |
| **Q** | Open quick actions, manage the held item or toggle automatic melee (off by default) |
| **Tab** | Open or close the survival menu |
| **X** | Look around or check the time |
| **V** | List nearby items and creatures |
| **Alt + V** | Insert an item into a container |
| **R** | With a ranged weapon equipped, tap to reload or hold to choose ammunition |
| **Z** | Crouch in 3D |
| **F5** | Open display, control, HUD and shader settings |
| **F6** | Cycle cameras in 3D or open settings in 2D |
| **Scroll / middle-drag** | Zoom or rotate the overhead camera |
| **Right-click** | Open the action menu for the tile under the cursor in overhead view |

![Equipment, inventory and clothing pockets in the survival menu](docs/images/ingame-inventory-modern-ui-2026-12-06.png)

## Play with friends

1. Save a nickname in Multiplayer. Use the same game build as the host. If mods are missing, review the list and choose **Download & join** only with a trusted host. Install unsupported mods manually.
2. The host selects a modern real-time world and opens a LAN or direct-connect room. Guests can join from the LAN list or enter the host’s IP address or domain and port. On EOS-enabled builds, the lobby connects automatically and its public list appears only on the title screen. The public roster combines multiple EOS lobbies. Players in other lobbies can see your nickname and play status, including during solo play. Save a nickname in Multiplayer and choose EOS Rooms on both PCs. The host creates a public or private room. Guests select it from the list or choose Join by code and enter the ten-character code. Private rooms appear in the list and require a password to join. Keep `EOSSDK-Win64-Shipping.dll` next to the game.
3. Create or resume a character. The host saves the world and characters. Guests should keep their local player identity files to resume their characters later.

A room holds up to 10 players including the host. Direct connections are unencrypted, so play only with people you trust. [Multiplayer guide](doc/MULTIPLAYER_PROVIDERS.md)

**Optional AI dialogue** is available under **F5 → API Settings**. In multiplayer, AI conversations and the game information selected by the host go to the host’s provider and use the host’s API quota. Standard NPC dialogue remains available with AI turned off.

## Characters and lighting

The Windows package includes the DeepSeek character, animations and 3D handheld items. Choose a different model or the original player sprite under **F5 → Player Model**.

The [Photon shader pack](https://modrinth.com/shader/photon-shader) and [UndeadPeople tileset](https://github.com/Xenikos/UndeadPeopleTileset) are optional downloads. Run `Install-Optional-Assets.cmd` to install them. Select the tileset in game options and the shader pack under **F5 → Shader Settings**. The bundled Iris runtime compiles and caches shaders automatically.

| Wet road reflections | Vehicle shadows in sunlight |
| :---: | :---: |
| ![Rainy weather](docs/images/photon-rainy-2026-11-08.png) | ![Clear weather](docs/images/photon-clear-2026-11-08.png) |

## Credits and licenses

- See the [license](LICENSE.txt) and [project credits](docs/ATTRIBUTION.md) for the original game and adaptations. When reusing code, retain applicable notices, describe your changes and link to [this project](https://github.com/Slime11123/cdda-modern-mode).
- **xxxxxxur** created the [DeepSeek Whale-tail Maid](https://github.com/xxxxxxur/deepseek-blender-model). This project converted it to VRM and adapted it for gameplay. The model has a separate [CC BY-NC-SA license](data/playermodels/DeepSeek/LICENSE.txt). **Slime11123** modeled the 3D handheld items.
- Animations come from Quaternius, Mesh2Motion, KinemIQ and KayKit. The crossbow reload adapts the infantry crossbowman animation by Wildfire Games for *0 A.D.* See the [animation credits](data/playeranimations/README.md) for sources, modifications and individual licenses.
