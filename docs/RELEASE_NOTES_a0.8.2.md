# a0.8.2 · 自定义 HUD、实时世界设置与联机交互

## 界面与背包

- 在 **F5 → 界面风格 → 编辑 UI 位置** 中拖动小地图、状态栏、快捷栏等面板，右键调整大小。保存后生效，也可以取消或恢复默认位置。
- 在生存菜单选中随身物品，点击 **放到周围**，再左键选择相邻八格之一。右键或 Esc 取消。穿戴中的物品需要先脱下。
- 实时模式下，生存菜单和简易拾取可以展开普通尸体口袋。解剖才能取得的内容仍需解剖，正在处理的尸体会显示提示。

## 现代实时世界

- 在已有实时世界的管理菜单选择 **调整现代实时设置**，可修改互动时间缩减倍率（1–100 倍，默认 10 倍）、游戏一天对应的现实分钟数和死亡不掉落。
- 制作、拆解和处理尸体等操作会显示预计耗时。原本不足两秒的适用操作即时完成，其余适用工作缩短后至少需要两秒。移动和战斗有各自的计时规则。
- 修复连续射击可能因投射物行程为零而中断的问题。

## 多人联机

- 队友可走到选中的 ATM 或健身器材再操作。到达 ATM 后由本人选择业务，走过去不会自动交易。
- 个人提示和受击反馈发给对应玩家，公共消息保留。相邻目标的伤害数字分开显示，减少重叠。
- 客机施法时重新检查材料、供电和角色状态。菜单过期时取消操作，避免误选其他目标或重复扣费。

## 安装与升级

关闭游戏，备份旧版 `user/`，将 Windows x64 玩家包完整解压到新的可写目录，直接双击 **`cataclysm-tiles.exe`**。默认 2D 和现代键位。F5 打开设置，3D 中按 F6 切换第一人称与俯视。

使用外部光影包时，先将随附的 `Iris-Tools.zip` 解压到游戏根目录，确认 `iris/` 与游戏程序同级。可双击 `Install-Optional-Assets.cmd` 下载 Photon 和 UndeadPeople。

Windows 实验版。建议房主与队友都升级至 a0.8.2。未启用 EOS 房间码，直连流量未加密，请只同可信玩家联机。

## English

Move and resize individual HUD panels in F5, place carried items on a neighboring tile and inspect ordinary corpse pockets in real time. Existing real-time worlds now let you adjust interaction speed, day length and inventory retention on death. Multiplayer updates cover walking up to ATMs and exercise equipment, personal notifications, combat feedback and spell resource checks.

Back up `user/`, extract the complete Windows x64 package to a writable folder and double-click `cataclysm-tiles.exe`. For external shaders, extract `Iris-Tools.zip` there so that `iris/` sits beside the game. Use matching game versions with trusted peers.

[上一版 / Previous release](RELEASE_NOTES_a0.8.1.md) · [原作贡献者 / Contributors](../UPSTREAM_AUTHORS.txt) · [署名与许可 / Credits](ATTRIBUTION.md)
