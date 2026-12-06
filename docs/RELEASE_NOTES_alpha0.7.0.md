# CDDA Modern Mode — Alpha 0.7.0

- **3D 角色：** Windows x64 玩家包内置默认 DeepSeek 鲸尾女仆（自行转换的 VRM 1.0）及完整的随包动作。F5 中可继续选择其他 VRM、MMD/PMX 模型或原版贴图。
- **高级远景：** 在 F5 画面设置中开启远景并选择「高级」。游戏会逐步绘制已加载地图以外的低细节地形；「旧版」和关闭选项仍保留。
- **可选素材安装：** 完整解压后双击 **Install-Optional-Assets.cmd**，可从维护者的下载源安装 Photon v1.4 光影包和 UndeadPeople（不死人）贴图包，随后在游戏选项中选择。游戏直接双击 **cataclysm-tiles.exe** 启动。

这是 Windows x64 实验性预发行版，保留 CDDA 回合制。升级前备份旧版存档。

### 素材署名
- DeepSeek 鲸尾女仆：[xxxxxxur 原始 Blender 模型](https://github.com/xxxxxxur/deepseek-blender-model)。本项目转换为 VRM 1.0，调整了骨骼、表情及材质等。该模型单独按 [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/) 非商业发布，改编须按相同许可分享。
- 动作：[Quaternius UAL](https://quaternius.com/packs/universalanimationlibrary.html)、[UAL2](https://quaternius.com/packs/universalanimationlibrary2.html)、[Mesh2Motion](https://github.com/Mesh2Motion/mesh2motion-assets)、[KayKit](https://kaylousberg.itch.io/kaykit-character-animations) 等。各素材来源与 CC0 声明见随包 playeranimations/README.md 及许可文件。
- Photon 和 UndeadPeople 由可选脚本下载，玩家 ZIP 不包含这些包。

## English

- **3D player characters:** The Windows x64 package includes the default DeepSeek avatar, converted to VRM 1.0, and the complete set of bundled movement and activity animations. VRM and MMD/PMX model selection is still available under F5.
- **Advanced Horizons:** In F5's graphics settings, enable distant terrain and select **Advanced**. This mode builds lower-detail terrain beyond the loaded map and progressively fills it in. The legacy mode and an off switch are still available.
- **Optional packs:** Double-click **Install-Optional-Assets.cmd** after extraction to download the pinned Photon v1.4 shader pack and UndeadPeople tileset from their maintainers. You can then select them in the game. The game itself launches directly via **cataclysm-tiles.exe**.

Experimental Windows x64 prerelease. CDDA remains turn-based. Back up existing saves before upgrading. The DeepSeek asset is separately licensed under CC BY-NC-SA 4.0; see playermodels/DeepSeek/LICENSE.txt. Animation notices are in playeranimations/.
