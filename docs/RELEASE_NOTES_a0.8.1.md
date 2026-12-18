# CDDA Modern Mode a0.8.1 · Windows x64

## 修复现代实时世界无法进入的问题

a0.8.0 仍检查开发预览开关。直接启动 Windows 玩家版时，创建角色和载入存档都可能被「此版本暂时无法游玩现代实时世界」拦住。a0.8.1 移除了这项要求。已有世界可直接重试，世界模式与存档格式保持不变。

在「读取世界」选中无角色的世界，点击「创建角色」或按 Enter。

- **新建角色** 从第一步开始自定义角色。
- **读取保存角色** 从已保存的角色模板创建角色，沿用当前选中的世界。要继续已有存档，请在「读取世界」选中存档并点击「进入游戏」。
- **随机角色** 生成一名可预览和调整的幸存者。
- **返回** 关闭小窗口，保留当前选择。Esc 也可返回。

升级前备份旧版的 `user/`。将 Windows 玩家包完整解压到新建的可写目录。要沿用旧存档和设置，请在游戏关闭时把备份的 `user/` 复制到新目录，双击 `cataclysm-tiles.exe` 启动。内置 Iris 会自动编译玩家选择的光影包。

## Modern real-time world fix

A leftover development check in a0.8.0 could block both character creation and loading when players launched the Windows game directly. The check is gone. You can retry with your existing world. The save format is unchanged.

In **Load World**, select an empty world and click **Create Character** or press Enter. Choose **New character**, **Load saved character** to use a template in this world, **Random character** to preview and edit a survivor, or **Back** to keep your world selection. To resume a game, select its save and choose **Enter Game**.

Back up `user/`, extract the entire Windows ZIP into a new writable folder and copy the backup there while the game is closed. Double-click `cataclysm-tiles.exe`. The included Iris tools compile selected shader packs automatically.

[Previous release / 上一版本](RELEASE_NOTES_a0.8.0.md) · [Original authors / 原作贡献者](../UPSTREAM_AUTHORS.txt) · [Attribution and licenses / 署名与许可](ATTRIBUTION.md)
