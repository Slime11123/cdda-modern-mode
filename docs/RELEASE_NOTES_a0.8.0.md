# CDDA Modern Mode a0.8.0 · Windows x64

## a0.8.0 · 现代实时世界、多人联机与 NPC 对话

全新安装默认使用 **2D 画面和现代键位**。按 **F5**，将画面模式改为 **3D** 并应用。已有设置会保留。

与上一公开版 [alpha0.7.0](https://github.com/Slime11123/cdda-modern-mode/releases/tag/alpha0.7.0) 相比，以下三项是本次主要更新。

- **现代实时世界**　创建世界时开启「现代实时模式」，设置游戏一天对应的现实分钟数和「死亡不掉落」。移动、制作、休息和驾驶期间，世界持续运转。默认仍为经典回合制。
- **多人联机**　在「多人模式」保存昵称，选择局域网或 IP 直连。房主选择现代实时存档，其他玩家可创建或恢复角色，一起探索、分工制作、驾驶或搭乘车辆。房主保存世界和角色。
- **可选的 NPC AI 对话**　在 F5 的「API 设置」中配置自己的服务，可分别开启玩家自由对话、附近 NPC 自主聊天和对话对态度的影响。启用后，对话和所选游戏信息会发送给该服务。

### 杂项更新

- 联机玩家列表显示延迟、流量与同步频率。直连只需 TCP，可另开 UDP 提高位置更新频率，UDP 不可用时回退到 TCP。
- 第三人称新增 315 个手持道具模型及配套动作，覆盖 339 个物品 ID。怪物受伤时可短暂显示当前图块包的 `animation_hit`，需要图块包提供该素材。
- 工作台完成的液体产物可按份数分给多个车载储罐，收取时会再次检查容量和液体类型。
- 光影包选择随用户配置保存。首次启动可沿用旧的共享选择。
- 修正同类 NPC 或怪物绕行时卡在拐角的问题，更新实时世界中睡醒后和日照变化时的工作照明。

### 安装与联机

先备份 `user/`，将 [Windows 玩家包](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.0/CDDA-Modern-Mode-a0.8.0-Windows-x64.zip) 完整解压到新的可写目录，双击 `cataclysm-tiles.exe`。GitHub 自动生成的 Source code 压缩包只含源码。F5 打开设置，3D 中 F6 循环切换三种视角。

联机双方请使用同一版本和模组。保留本地身份文件，改昵称无法恢复身份。房间上限为 10 人（含房主），开发测试覆盖过同机四人。跨设备、十人满房和旧档迁移尚未全面验证。此包未启用 EOS。直连数据未加密，只邀请可信玩家。[联机指南](https://github.com/Slime11123/cdda-modern-mode/blob/a0.8.0/doc/MULTIPLAYER_PROVIDERS.md)

## a0.8.0 · Real-time worlds, multiplayer and NPC dialogue

New installs start in **2D with modern controls**. Press **F5**, select **3D** and apply. Existing preferences are preserved.

Three major additions since the previous public release, [alpha0.7.0](https://github.com/Slime11123/cdda-modern-mode/releases/tag/alpha0.7.0).

- **Modern real-time worlds.** Enable Modern realtime mode when creating a world. Choose the real minutes per game day and whether to keep inventory on death. Time advances as you move, craft, rest or drive. Classic turn-based play remains the default.
- **Multiplayer.** Save your name in Multiplayer and choose LAN or Direct IP. The host selects a modern real-time save. Guests can create or resume characters, explore together, share crafting work and ride or drive vehicles. The host saves the world and characters.
- **Optional AI dialogue.** Configure your own provider under F5 → API Settings. Toggle free conversation, nearby NPC chatter and social effects separately. Enabling this feature sends dialogue and selected game context to the provider.

### Other changes

- The player list reports latency, traffic and update rate. Direct IP works over TCP alone. Optional UDP motion updates fall back to TCP if needed.
- Third-person characters display 315 held models covering 339 item IDs, with new animations. Monsters briefly show a hit sprite when the tileset provides `animation_hit`.
- Split liquid crafting output between vehicle tanks. Capacity and liquid type are checked again at collection.
- Shader pack selection is saved per profile with fallback to the old shared selection.
- Fixed NPCs and monsters getting stuck while passing peers. Work lighting now follows daylight changes and waking from accelerated sleep.

Back up `user/`, extract the entire [Windows ZIP](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.0/CDDA-Modern-Mode-a0.8.0-Windows-x64.zip) to a fresh writable folder and run `cataclysm-tiles.exe`. F5 opens settings. F6 cycles the three 3D views. Use matching versions and mods and keep your local identity files. Four players have been tested on one PC. Separate devices, ten-player rooms and old save migration remain unverified. EOS is disabled. Direct traffic is unencrypted. Invite trusted players only. [Multiplayer guide](https://github.com/Slime11123/cdda-modern-mode/blob/a0.8.0/doc/MULTIPLAYER_PROVIDERS.md)

### 资源与署名 / Credits

- [CDDA 0.I-1](https://github.com/CleverRaven/Cataclysm-DDA) · [DeepSeek by xxxxxxur](https://github.com/xxxxxxur/deepseek-blender-model) · VRM conversion under CC BY-NC-SA 4.0.
- Quaternius, Mesh2Motion, KayKit and KinemIQ animations (CC0). Adapted 0 A.D. animation by Wildfire Games (CC BY-SA 3.0). See `playeranimations/` for individual notices.
- 手持道具使用程序生成的材质，物品映射、配色及外形参数参考 [UndeadPeopleUnpacked](https://github.com/eremtsov/UndeadPeopleUnpacked/tree/a821c120cccd898c14484cdbb5c9d52c1231dd40)。Held props use procedural materials with item mapping, palette and shape references from this project. Original sprites are excluded.
- Photon v1.4 和 UndeadPeople 可通过 `Install-Optional-Assets.cmd` 另行下载。Both packs are optional downloads.
