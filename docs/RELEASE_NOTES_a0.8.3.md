# CDDA Modern Mode a0.8.3

相对 a0.8.2-r1，本版集中补齐联机访客的操作和玩法。

- **背包与容器**：支持在附近容器之间移物，包括空容器。把物品拖到右侧容器图标，成功放入后自动打开；装不下、目标变化或取消时不自动切换。访客可按数量、多选移物，也可选择倒入液体的数量。
- **按键与拾取**：访客可使用本机的现代或自定义键位。面板键可开关面板；Esc 关闭当前窗口或打开暂停菜单，不会直接离开房间。Q 打开快捷行动。附近只有一件可拾取物品时直接拾取，多件时打开清单。2D 缩放遵循绑定。
- **建造与制作**：访客可从建造页选址、开工和续建。制作可以手选替代原料和工具；连续制作只沿用上次的选择，用尽时停下，不会擅自改用别的材料。
- **角色与世界**：补齐访客创角时的起始武术选择、可用的个人开局任务、随从指令、营地，以及部分变异和义体操作。新增义体点火与非车辆门锁操作；取消或目标失效不扣电。运送货物、直升机加油、返回基地任务只绑定已加载的合适地点；找不到时会提示，不会生成地图。
- **3D 可见范围**：访客能看到有限范围内已可见的上下楼层，不显示未知区域。

房主仍管理世界、房间和存档。并非所有原版交互、脚本或义体都支持访客。建议房主和访客使用相同版本。

下载带 Iris 的 Windows x64 ZIP，完整解压到可写的新目录，双击 `cataclysm-tiles.exe`。升级前备份旧版存档。GitHub 自动生成的源代码 ZIP 不是可直接运行的游戏包。

本次发布只做干净源码构建及静态包校验，未额外进行游戏测试。

## English

Compared with a0.8.2-r1, this release improves multiplayer guest controls and interactions.

- **Inventory and containers:** Move items between nearby containers, including empty ones. Drop an item on a container icon to open the destination after a successful transfer. A full or changed destination, or cancellation, does not switch panels. Guests can transfer selected quantities or multiple items, and choose how much liquid to pour.
- **Controls and pickup:** Guest play respects modern and custom bindings. The panel shortcut opens and closes the panel; Esc dismisses the current overlay or opens the pause menu without leaving the room. Q opens Quick Actions; quick pickup takes one nearby item or lists multiple choices. 2D zoom follows its bindings.
- **Construction and crafting:** Guests can select sites and start or resume construction. Crafting supports choosing alternative components and tools. Repeat crafting reuses the selected combination and stops if it runs short.
- **Characters and world:** Guests can choose eligible starting martial arts and use more personal opening missions, companion orders, camp and selected mutation/bionic actions. Targeted ignition and non-vehicle locks are available through their bionics; canceled or invalid targets do not consume power. Selected travel missions use already-loaded sites and never generate a new one.
- **3D visibility:** Guests can see a limited range of visible storeys above and below without revealing unexplored areas.

World, room and save management remain host-only. Not every vanilla interaction, script or bionic is supported for guests. Use the same version in one room.

Download the Windows x64 Iris ZIP, extract it to a new writable folder and double-click `cataclysm-tiles.exe`. Back up your saves before upgrading. GitHub's automatic source archive is not the playable package.

This release was built from clean source and statically checked. No additional gameplay tests were run for the release.
