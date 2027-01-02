# CDDA Modern Mode

[English](README.md) · [**下载 Windows x64 玩家包**](https://github.com/Slime11123/cdda-modern-mode/releases) · [反馈问题](https://github.com/Slime11123/cdda-modern-mode/issues)

在《大灾变：浩劫余生》中搜集物资、搭建避难所、修理载具。你可以用第一人称搜索房间，切到俯视视角规划撤退路线，也可以和朋友分工，一人驾驶，其他人负责警戒和补给。

> Whales 创作了 Cataclysm，[CDDA 贡献者](UPSTREAM_AUTHORS.txt) 共同开发了[《大灾变：浩劫余生》](https://github.com/CleverRaven/Cataclysm-DDA/tree/7b2efa5cea38e4d4d97dd0e63b28b9148623da59)。[Slime11123](https://github.com/Slime11123) 使用 OpenAI GPT 辅助编写代码，开发了这个非官方改编项目。原作与适用的改编内容采用 [CC BY-SA](https://creativecommons.org/licenses/by-sa/3.0/) 许可。[原作声明](UPSTREAM_LICENSE.txt) · [项目署名](docs/ATTRIBUTION.md)

<p>
  <a href="https://github.com/Slime11123"><img src="https://avatars.githubusercontent.com/u/129589841?v=4" alt="Slime11123" width="48" height="48" align="middle"></a>
  &nbsp; <strong><a href="https://github.com/Slime11123">Slime11123</a></strong> · Modern Mode 创建者与主要开发者
</p>

Modern Mode 是我在业余时间做着玩的个人项目。还有很多地方做得不够好，还请大家多多包容。谢谢你愿意来玩！如果遇到了问题，或是有什么好点子，也欢迎告诉我。

![第三人称视角下的游戏实景](docs/images/ingame-gameplay-third-person-2026-12-06.png)

## 选择玩法

- **经典回合制**　默认模式。每次行动消耗时间，轮到你时可以停下来观察、规划路线和整理装备。
- **现代实时制**　创建世界时开启。即使站着不动，附近的怪物也会继续行动。留意攻击预警，利用出手前的时间闪避。开始制作或拆解前，先找个安全的位置。
- **自由切换视角**　两种时间模式都能使用 2D 或 3D 画面。按 **F5** 调整画面、操作和 HUD，进入 3D 世界后按 **F6** 切换第一人称、俯视和第三人称。
- **生存管理**　按 **Tab** 查看身体状态、背包和装备，管理衣物口袋与容器，查找制作配方或安排建造。启用「大魔法」模组后，还能在这里管理法术。

## 安装与启动

1. 打开 [GitHub Releases](https://github.com/Slime11123/cdda-modern-mode/releases)，在附件中下载文件名以 `Windows-x64-Iris.zip` 结尾的玩家包。GitHub 自动生成的 `Source code` 压缩包仅含源码。
2. 将 ZIP **完整解压到新的可写目录**，保留所有 DLL 和 `iris/` 等子目录。升级前请先备份原目录中的 `user/`，其中有存档和个人设置。
3. 双击根目录的 **`cataclysm-tiles.exe`**。无需另装启动器、Python 或着色器编译工具。

## 现代键位

| 按键 | 操作 |
| --- | --- |
| **W / A / S / D** | 移动 |
| **鼠标** | 观察、瞄准和选择目标 |
| **E** | 与目标互动、选择方向或攀爬 |
| **Q** | 打开快捷行动轮盘，管理手上物品或切换自动近战攻击（默认关闭） |
| **Tab** | 打开或关闭生存菜单 |
| **X** | 观察周围或查看时间 |
| **V** | 查看附近物品和生物 |
| **Alt + V** | 将物品放入容器 |
| **R** | 手持远程武器时，短按自动换弹，长按选择弹药 |
| **Z** | 在 3D 中蹲伏 |
| **F5** | 打开画面、控制、HUD 和光影设置 |
| **F6** | 在 3D 中切换视角，在 2D 中打开设置 |
| **滚轮 / 中键拖动** | 俯视时缩放或旋转镜头 |
| **右键** | 俯视时打开鼠标所指地块的操作菜单 |

![生存菜单中的装备、背包和衣物口袋](docs/images/ingame-inventory-modern-ui-2026-12-06.png)

## 和朋友联机

1. 所有玩家在「多人模式」保存昵称，使用相同的游戏版本。缺少模组时，请先查看清单，只对可信房主选择「下载并加入」。不支持传输的模组请手动安装。
2. 房主选择现代实时世界，建立局域网或直连房间。其他玩家从局域网列表加入，或输入房主的 IP 地址或域名及端口。支持 EOS 的版本启动后会自动连接大厅，公共列表仅在主界面显示，名单会合并多个 EOS 大厅的信息，其他大厅的玩家也能看到你的昵称和游戏状态，包括单人游玩状态。双方在「多人模式」保存昵称，选择「EOS 房间列表」。房主创建公开或私密房间，客机从列表选择房间或点击「按房间码加入」并输入十位房间码。私密房间也会显示在列表中，加入时需要密码。请保留游戏旁的 `EOSSDK-Win64-Shipping.dll`。
3. 加入后创建或恢复角色。世界和角色由房主保存，客机请保留本机的玩家身份文件，方便下次继续游玩。

房间最多容纳 10 人，含房主。直连通信未加密，请只与可信玩家联机。[联机指南](doc/MULTIPLAYER_PROVIDERS.md)

**可选的 NPC AI 对话**可在 **F5 → API 设置** 中配置。联机时，玩家输入的 AI 对话和房主选定的游戏信息会发送给房主的服务商，并消耗房主的 API 额度。关闭 AI 对话后仍可使用原版对话。

## 角色与光影

玩家包内置 DeepSeek 角色模型、动作和 3D 手持道具。可在 **F5 → 玩家角色模型** 中切换到原版人物贴图或其他模型。

[Photon 光影包](https://modrinth.com/shader/photon-shader)和 [UndeadPeople 图块包](https://github.com/Xenikos/UndeadPeopleTileset)需单独下载。可运行 `Install-Optional-Assets.cmd` 安装，在游戏选项中选择图块包，再在 **F5 → 光影设置** 中选择光影包。内置的 Iris 会自动编译并缓存着色器。

| 雨天的路面反射 | 晴天的车辆阴影 |
| :---: | :---: |
| ![雨天实景](docs/images/photon-rainy-2026-11-08.png) | ![晴天实景](docs/images/photon-clear-2026-11-08.png) |

## 署名与许可

- 原作与改编代码的来源和许可见 [LICENSE](LICENSE.txt) 和[项目署名](docs/ATTRIBUTION.md)。复用时请保留适用的版权与许可声明，注明改动并链接到[本项目](https://github.com/Slime11123/cdda-modern-mode)。
- [DeepSeek 鲸尾女仆](https://github.com/xxxxxxur/deepseek-blender-model)由 **xxxxxxur** 制作，本项目将其转换为 VRM 并适配游戏。模型单独采用 [CC BY-NC-SA](data/playermodels/DeepSeek/LICENSE.txt) 许可。3D 手持道具由 **Slime11123** 建模。
- 动作素材来自 Quaternius、Mesh2Motion、KinemIQ 和 KayKit。弩装填动作改编自 Wildfire Games 为《0 A.D.》制作的步兵弩手动画。各项来源、改动与独立许可见[动作资源署名](data/playeranimations/README.md)。
