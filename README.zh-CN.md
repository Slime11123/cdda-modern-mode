# CDDA Modern Mode

**让《大灾变：浩劫余生》（CDDA）拥有第一人称 3D 画面与现代化操作。**

> **原作署名**　Whales 创作了 Cataclysm。[CDDA 贡献者](UPSTREAM_AUTHORS.txt) 共同开发了[《大灾变：浩劫余生》0.I-1](https://github.com/CleverRaven/Cataclysm-DDA/tree/7b2efa5cea38e4d4d97dd0e63b28b9148623da59)。主体采用 [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/)，另见[原版许可声明](UPSTREAM_LICENSE.txt)。
>
> **非官方改编**　Slime11123 使用 OpenAI GPT 生成代码并辅助开发 Modern Mode 的新增功能，包括 3D 渲染、现代操作、实时玩法和多人联机。[改动与署名](docs/ATTRIBUTION.md)

[English](README.md) · [**下载 Windows 游戏**](https://github.com/Slime11123/cdda-modern-mode/releases/tag/a0.9.1) · [提交问题反馈](https://github.com/Slime11123/cdda-modern-mode/issues) · [开发状态](docs/DEVELOPMENT_STATUS.md)

<p>
  <a href="https://github.com/Slime11123"><img src="https://avatars.githubusercontent.com/u/129589841?v=4" alt="Slime11123" width="48" height="48" align="middle"></a>
  &nbsp; <strong><a href="https://github.com/Slime11123">Slime11123</a></strong> · Modern Mode 创建者与主要开发者
</p>

Modern Mode 是我在业余时间做着玩的个人项目。还有很多地方做得不够好，还请大家多多包容。谢谢你愿意来玩！如果遇到了问题，或是有什么好点子，也欢迎告诉我。

---

## a0.9.1 · 生物特殊动作、法术特效与实时制节奏调整

实时制 2D 和 3D 视角新增生物特殊技能、死亡、尸体复活和进化动画。大魔法新增法术轨迹与命中特效，并支持绑定数字快捷键。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.9.1/CDDA-Modern-Mode-a0.9.1-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.9.1.md)

## a0.9.0 · 生物攻击动画、联机交互与载具修复

实时制 2D 和 3D 视角下，生物会配合近战预警做出挥击、扑咬或冲撞动作。使用 UndeadPeople、UltiCa、AltiCa 或 ChibiUltica 时，可分别开关攻击、行走和倒地动画。字符替代图像保持静止。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.9.0/CDDA-Modern-Mode-a0.9.0-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.9.0.md)

## 0.8.9 · 实时施法、模组管理与生存交互

启用「大魔法」后，可从生存菜单或快捷行动打开法术页，搜索和收藏已学法术及装备提供的法术。选定法术后可预览射程和影响范围，状态栏会显示法力。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/0.8.9/CDDA-Modern-Mode-0.8.9-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_0.8.9.md)

## a0.8.8-1 · Windows 长路径与联机加入修复

修复 Windows 下安装目录过深时部分配方等 JSON 文件读取失败的问题。联机加入失败时，游戏会提示具体原因。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.8-1/CDDA-Modern-Mode-a0.8.8-1-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.8-1.md)

## a0.8.8 · 怪物攻击预警、联机显示与拾取设置

现代实时制下，怪物出手前会显示攻击预警。玩家可以趁前摇移动，攻击结算时会重新检查原目标，避免误伤刚走进目标格的角色。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.8/CDDA-Modern-Mode-a0.8.8-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.8.md)

## a0.8.7 · 长柄武器、窗帘窥视与联机 NPC 对话

- **长柄武器**　实时制下，单击左键近战，按住右键架起武器后点按或按住左键突刺。回合制第一、第三人称下，右键瞄准，左键突刺，再按右键或 Esc 取消瞄准。准星会提示目标过远或路径受阻，命中反馈只发给攻击者。

联机 AI 对话使用房主的 API，消耗房主的额度。访客输入的对话和房主勾选的游戏信息会发给房主的服务商。房主可在 **F5 → API 设置** 关闭「多人模式下允许其他玩家附近的 NPC 进行 AI 对话」。此时访客不能使用 AI 自由对话，NPC 自主聊天仅限房主附近。原版对话仍可使用。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.7/CDDA-Modern-Mode-a0.8.7-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.7.md)

## a0.8.6 · 近战轮盘、攻击预警与背包操作

- **近战轮盘**　有多种可选招式时，用鼠标中键打开轮盘。选择格挡后按住左键防御，松开结束。可用招式取决于当前武器、武术和角色条件。联机时每位玩家独立选择，房主校验并结算。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.6/CDDA-Modern-Mode-a0.8.6-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.6.md)

## a0.8.5 · 附近生物、车辆状态与联机交互

- **附近生物**　列表显示方位、生命值和态度。选中生物后，画面会标记它的位置，侧栏也会避开目标。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.5/CDDA-Modern-Mode-a0.8.5-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.5.md)

## a0.8.4 · 枪械改造、车辆工作台与实时战斗

- **枪械与车辆**　按配件槽查看背包里的兼容配件，对照枪械性能、安装成功率和损坏风险，点击“完成”确认。车辆工作台可在车身图上点选位置，查看该处部件与耐久度。

[下载 Windows x64 玩家包（内置 Iris）](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.4/CDDA-Modern-Mode-a0.8.4-Windows-x64-Iris.zip) · [Changes / 更新日志](docs/RELEASE_NOTES_a0.8.4.md)

## a0.8.3 · 联机访客操作与玩法补全

访客可以使用自己的键位、按 Esc 打开暂停菜单、在附近容器之间拖移物品、手选制作替代材料，并可开工或续建。本版也补齐了部分开局任务、随从指令、指定目标的义体操作和 3D 楼层显示。

[下载内含 Iris 的 Windows x64 ZIP](https://github.com/Slime11123/cdda-modern-mode/releases/download/a0.8.3/CDDA-Modern-Mode-a0.8.3-Windows-x64-Iris.zip) · [a0.8.3 更新日志](docs/RELEASE_NOTES_a0.8.3.md)

## a0.8.2 · 自定义 HUD、实时世界设置与联机交互

在 **F5 → 界面风格** 中拖动面板并调整大小，在生存菜单选择周围八格放置物品。已有实时世界也能调整互动时间倍率、一天时长和死亡不掉落。联机队友可以走到 ATM 和健身器材前操作，个人提示和受击反馈按玩家分别发送。

全新安装默认使用 **2D 画面和现代键位**。按 **F5**，将画面模式改为 **3D** 并应用。已有设置会保留。

### a0.8 系列主要功能

- **现代实时世界**　创建世界时开启「现代实时模式」，设置游戏一天对应的现实分钟数和「死亡不掉落」。移动、制作、休息和驾驶期间，世界持续运转。默认仍为经典回合制。
- **多人联机**　在「多人模式」保存昵称，选择局域网或 IP 直连。房主选择现代实时存档，其他玩家可创建或恢复角色，一起探索、分工制作、驾驶或搭乘车辆。房主保存世界和角色。
- **可选的 NPC AI 对话**　在 F5 的「API 设置」中配置自己的服务，可分别开启玩家自由对话、附近 NPC 自主聊天和对话对态度的影响。启用后，对话和所选游戏信息会发送给该服务。

**杂项更新**包括第三人称手持道具（315 个模型，覆盖 339 个物品 ID）和配套动作、怪物受击反馈、多人连接统计、制作液体分装到多个车载储罐，以及按用户保存光影包选择。

> Windows x64 实验版。房间上限含房主共 10 人，已有同机四人测试记录。跨设备和十人满房尚未验证。此包未启用 EOS 房间码。直连数据未加密，请只和可信玩家联机。

[下载 Windows x64 玩家包](https://github.com/Slime11123/cdda-modern-mode/releases/tag/a0.8.2-r1) · [详细更新日志](docs/RELEASE_NOTES_a0.8.2.md) · [联机指南](doc/MULTIPLAYER_PROVIDERS.md)

## 在第一人称世界中体验 CDDA

探索第一人称 3D 建筑、车辆、家具、天气与怪物，在经典回合制或现代实时世界中使用现代操作。玩家可以随时切换经典 2D 与现代 3D，无需重新启动游戏。

回合制和实时模式下，所有 3D 视角都会在怪物受到伤害时短暂显示当前贴图包提供的受击贴图（`animation_hit`）。该效果需要贴图包包含这张贴图。

| 3D 世界 | 现代生存操作 | 实验性光影 |
| :--- | :--- | :--- |
| 多层建筑、家具、车辆、天气和精灵素材 | WASD、鼠标准星、交互轮盘、背包与生存综合菜单 | SDL GPU、HDR、太阳阴影、雨天反射与光影质量设置 |

## 实机画面

| 雨天：云层、降雨与地面反射 | 晴天：蓝天、阳光与车辆阴影 |
| :---: | :---: |
| ![CDDA Modern Mode 雨天 Photon 风格光影](docs/images/photon-rainy-2026-11-08.png) | ![CDDA Modern Mode 晴天 Photon 风格光影](docs/images/photon-clear-2026-11-08.png) |

**第三人称 3D 实机画面**

![使用默认 DeepSeek 模型的第三人称实机画面](docs/images/ingame-gameplay-third-person-2026-12-06.png)

**现代背包与真实口袋界面**

![CDDA Modern Mode 现代背包、装备与真实口袋的实机画面](docs/images/ingame-inventory-modern-ui-2026-12-06.png)

*以上均为开发者提供的真实游戏截图；画面效果、帧数与所选图块包和电脑硬件有关。*

## 默认 3D 玩家模型与动作包

- **DeepSeek 鲸尾女仆：** 原始角色与 Blender 模型由 **xxxxxxur** 制作，来源为 [deepseek-blender-model](https://github.com/xxxxxxur/deepseek-blender-model)。游戏使用本项目自行转换的 VRM 1.0 版本，适配了骨骼绑定、表情、卡通材质与头发和衣物的辅助骨骼。模型单独采用 [CC BY-NC-SA 4.0（署名、非商业性使用、相同方式共享）](https://creativecommons.org/licenses/by-nc-sa/4.0/)，详见[模型署名与许可](data/playermodels/DeepSeek/LICENSE.txt)。
- **默认选择：** 安装包内带有该 VRM 时，新设置默认选择 DeepSeek。已有设置保留，也可以在 **F5 → 玩家角色模型** 切换成原版人物贴图或其他模型。Alpha 0.7.0 及以上的 Windows 玩家包已自带该模型。
- **动作包（CC0 1.0）：** Quaternius [Universal Animation Library Standard](https://quaternius.com/packs/universalanimationlibrary.html)（[下载页](https://quaternius.itch.io/universal-animation-library)）、[Universal Animation Library 2 Standard](https://quaternius.com/packs/universalanimationlibrary2.html)（[下载页](https://quaternius.itch.io/universal-animation-library-2)），以及 [Mesh2Motion](https://github.com/Mesh2Motion/mesh2motion-app#licenses)（[原始素材仓库](https://github.com/Mesh2Motion/mesh2motion-assets)）。详见[动作资源署名](data/playeranimations/README.md)。
- **弩装填动画**由 [Wildfire Games](https://wildfiregames.com/) 为《0 A.D.》制作。本项目从[步兵弩手动画](https://svn.wildfiregames.com/public/ps/trunk/binaries/data/mods/public/art/animation/biped/infantry/crossbowman/) `attack_ranged.dae` 中截取装填片段，转换为 glTF，并适配 VRM 和 PMX 角色的上半身动作。[原作](https://svn.wildfiregames.com/public/ps/trunk/binaries/data/mods/public/art/LICENSE.txt)及改编片段均采用 [CC BY-SA 3.0（署名、相同方式共享）](https://creativecommons.org/licenses/by-sa/3.0/) 许可。

## 往期版本 · Alpha 0.7.0 3D 角色与高级远景

- **3D 角色：** Windows x64 玩家包内置默认 DeepSeek 鲸尾女仆（自行转换的 VRM 1.0）及完整的随包动作。F5 中可继续选择其他 VRM、MMD/PMX 模型或原版贴图。
- **高级远景：** 在 F5 画面设置中开启远景并选择「高级」。游戏会逐步绘制已加载地图以外的低细节地形；「旧版」和关闭选项仍保留。
- **可选素材安装：** 完整解压后双击 **Install-Optional-Assets.cmd**，可从维护者的下载源安装 Photon v1.4 光影包和 UndeadPeople（不死人）贴图包，随后在游戏选项中选择。游戏直接双击 **cataclysm-tiles.exe** 启动。

[下载 Alpha 0.7.0](https://github.com/Slime11123/cdda-modern-mode/releases/tag/alpha0.7.0) · [完整更新说明](docs/RELEASE_NOTES_alpha0.7.0.md)

## Alpha 0.6.2：内置 Cataclysm Iris 与着色器缓存

- **开箱即用：** 游戏内置光影编译运行库，无需安装 Python 或编译工具；沿用 F5 光影设置界面。
- **快速缓存：** 直接读取已校验的 DXIL 及反射信息；Photon 本地测试着色器准备耗时 16.431 秒降至 0.256 秒（85/85 命中）。
- **画面修复：** 墙体、家具与门的表面光照，远景地块接缝、F6 天空历史帧、角色光影及车顶遮挡。
- **杂项：** 主菜单动态背景、加载流程、菜单及 2D 上下爬交互优化。

跳过 Alpha 0.6.1。详见 [Alpha 0.6.2 完整更新日志](docs/RELEASE_NOTES_alpha0.6.2.md)。当前为 Alpha 实验性版本，光影和显卡兼容性持续优化。

## Windows x64 下载与安装

1. 前往 [GitHub Releases 下载页面](https://github.com/Slime11123/cdda-modern-mode/releases)，选择最新版带 **Windows-x64** 名称的 ZIP。
2. 将 ZIP **完整解压**到可写入的新文件夹，保留全部 DLL 以及 `data/`、`gfx/`、`lang/`、`playeranimations/`、`playermodels/` 目录。保留 EXE 旁内置的 `iris/` 目录，在 F5 光影设置中选择已安装的光影包即可自动编译。
3. **直接双击 `cataclysm-tiles.exe`**，即可启动游戏。
4. 按 **F5**（2D 中也可按 F6）更改 2D/3D、控制方式、HUD 和光影质量。3D 世界中 **F6** 切换视角。升级前备份旧版 `user/` 存档与设置。

已有玩家的字体、终端尺寸和缩放设置将保留。

## 默认操作

| 按键 | 操作 |
| :--- | :--- |
| **W / A / S / D** | 现代模式移动 |
| **鼠标** | 观察、准星瞄准和物体选择 |
| **E** | 交互、方向选择、爬梯及攀爬水管 |
| **Q** | 快捷行动轮盘 |
| **R（现代键位）** | 手持远程武器时短按自动换弹，长按打开随身弹药轮盘。点击弹种确认，Esc 取消 |
| **Tab** | 打开／关闭综合生存菜单 |
| **Z（3D 模式）** | 蹲伏 |
| **F5** | 统一画面、操作与 HUD 设置 |
| **F6（3D 世界）** | 循环切换第一人称、俯视和第三人称。2D 中打开设置 |
| **滚轮 / 中键拖动（上帝视角）** | 缩放 / 绕玩家旋转镜头 |
| **右键（上帝视角）** | 在鼠标所指地块打开现代下拉菜单 |

经典回合制保留原版行动点和技能规则。现代实时模式仍在开发，部分复杂操作会打开原版对话框。

## 推荐第三方资源

**Photon 光影包 v1.4 — 本地开发测试版本，推荐搭配使用（`photon_v1.4.zip`）：** [Photon 官方 Modrinth 下载](https://modrinth.com/shader/photon-shader/version/v1.4) · [作者 GitHub 仓库](https://github.com/sixthsurge/photon)。玩家可自行把下载的 ZIP 放入 `shaderpacks/`，在 F5 光影设置扫描选择。Cataclysm Iris 负责光影包适配，多阶段渲染兼容性持续开发。

**UndeadPeople（不死人）图块包 — 推荐搭配使用：** [维护者 GitHub 仓库](https://github.com/Xenikos/UndeadPeopleTileset)。请自行下载安装到 `gfx/` 并在游戏选项中选择。

所有第三方素材均归原作者所有，请遵守其授权与署名要求。

## 开发状态与开源许可

本项目仍是 **Alpha 实验版**，复杂车辆、跨层建筑、不同光影包、硬件兼容、长时间生存和旧存档迁移等方面尚未完成全面验收。

- [Alpha 0.4.0 更新日志](docs/RELEASE_NOTES_alpha0.4.0.md) · [Alpha 0.3.2 更新日志](docs/RELEASE_NOTES_alpha0.3.2.md) · [Alpha 0.3.1 更新日志](docs/RELEASE_NOTES_alpha0.3.1.md) · [光影兼容性说明](docs/MC_SHADERPACK_COMPATIBILITY.md) · [3D 开发进度](docs/FP3D_PROGRESS.md)
- [开发状态](docs/DEVELOPMENT_STATUS.md) · [现代化操作](docs/FP3D_0I1_MODERN_CONTROLS.md) · [版权署名](docs/ATTRIBUTION.md)
- 开发构建：Windows / CMake / SDL3 Tiles (SDL 3.4+) / SDL GPU，配置 `TILES=ON` 与 `ENABLE_FP3D=ON`，参考 [CMake 编译指南](doc/c++/COMPILING-CMAKE.md)。

CDDA 原始项目与贡献者见 [CleverRaven/Cataclysm-DDA](https://github.com/CleverRaven/Cataclysm-DDA)。上游主要源码与内容采用 **CC BY-SA 3.0**，字体、运行库等组件可能有单独许可证。参见 [LICENSE.txt](LICENSE.txt) 和 [版权说明](docs/ATTRIBUTION.md)。

### 源码引用与署名

如果你引用、复用或改编 CDDA Modern Mode 的新增或修改代码，请在你的 README、鸣谢页或随附文档中注明来源，并附上本仓库链接。方便的话，也请链接到你使用的具体文件或提交，便于读者追溯。

推荐署名　[《大灾变：浩劫余生》](https://github.com/CleverRaven/Cataclysm-DDA)由 Whales 和 [CDDA 贡献者](UPSTREAM_AUTHORS.txt)共同创作，Slime11123 及其他项目贡献者将其改编为 [CDDA Modern Mode](https://github.com/Slime11123/cdda-modern-mode)。适用的 CDDA 改编内容按 [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/) 共享，其他组件见[单独声明](docs/ATTRIBUTION.md)。

请保留适用的版权、许可证及上游 CDDA 署名声明。发布修改后的代码时，请注明改动，并遵循相关文件适用的许可证，包括适用时的相同方式共享条款。本说明不增加许可证以外的限制。

---

**CDDA Modern Mode — 社区独立开发项目。**
