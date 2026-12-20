# CDDA Modern Mode a0.8.4

## a0.8.4 · 枪械改造、车辆工作台与实时战斗

- **枪械与车辆**　按配件槽查看背包里的兼容配件，对照枪械性能、安装成功率和损坏风险，点击“完成”确认。车辆工作台可在车身图上点选位置，查看该处部件与耐久度。
- **房主管理**　在房间聊天输入 `/tp 玩家名` 前往队友身边，或用 `/tp 玩家A 玩家B` 将 A 传送到 B 身边。`/kick 玩家名` 可移出访客。名字有歧义时取消操作。
- **联机访客**　补齐物品详情、个人侧栏、区域设置和部分任务交互。翻页选择宠物背包物品、机器人或文件时保留目标。修复部分任务奖励、义体效果和物品信息错误使用房主角色的问题。
- **实时战斗**　改进部分怪物的拉拽、扑击、击飞和撞车表现。拖行中逐步检查墙角、障碍和旁人。喷吐与抽击特效跟随实际攻击，访客只看到视野允许的牵引效果。
- **状态与画面**　修正实时模式下部分恢复和持续效果的计时，清除来源已消失的抓取状态。修复复活后仍保持 3D 死亡姿势、2D 僵尸受击时外观跳变的问题。
- **主菜单与资源**　新增“开启主界面动态背景”选项，关闭后停止后台场景模拟。压缩手持模型数据，保留 315 个模型及对应的 339 个物品 ID。

联机建议全员升级到同一版本。本包支持局域网和 IP 直连，未启用 EOS 房间码。部分原版交互仍仅限房主。

## a0.8.4 · Gun modifications, vehicle workbench and real-time combat

- **Equipment** — Select compatible attachments by slot, review weapon stats and installation risks, then confirm with Done. Click a vehicle tile to inspect parts and durability.
- **Host commands** — Use `/tp name` to join a player, `/tp A B` to move A to B, or `/kick name` to remove a guest. Ambiguous names cancel the command.
- **Guest play** — Item details and sidebar values reflect the guest. Paged menus keep the selected pet item, robot or file. Fixes cover quest rewards, bionic effects and zone settings.
- **Combat** — Improved monster pulls, lunges, knockback, vehicle impacts and attack effects. Dragging checks obstacles and bystanders along the path.
- **Fixes** — Corrected recovery timers, stale grabs, lingering death poses after respawn and changing zombie sprites on hit. The animated menu background can be disabled. Smaller held meshes retain all 315 models and 339 item IDs.

Use matching versions for LAN or direct IP. EOS room codes are disabled. Some actions remain host-only.
