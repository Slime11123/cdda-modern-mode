# CDDA Modern Mode a0.8.8

## a0.8.8 · 怪物攻击预警、联机显示与拾取设置

现代实时制下，怪物出手前会显示攻击预警。玩家可以趁前摇移动，攻击结算时会重新检查原目标，避免误伤刚走进目标格的角色。

- **联机操作**　客机改变操作时优先发送新输入。房主在同一时间预算内处理各玩家的输入，避免突发消息让游戏时钟加速。
- **血条与标记**　客机按自己的视野显示怪物血量和状态图标。可复活尸体被其他物品盖住时仍有标记，砸烂后会更新。
- **像素画面**　统一单机、房主和客机的光照采样方式。客机地面边缘和鼠标选格使用同一套坐标，减少点击偏移。
- **拾取与世界设置**　可为简易拾取和生存菜单的附近物品设置默认展开容器。手动展开或收起优先。已保存世界的现代实时设置支持鼠标和键盘操作。

## a0.8.8 · Monster attack warnings, multiplayer visuals and pickup settings

In real-time mode, monsters signal attacks before they land. You can move during the windup. The game rechecks the original target so a newcomer stepping into the same tile does not inherit the attack.

- **Multiplayer controls** — Guests send control changes promptly. The host processes all players’ inputs within a shared time budget so bursts of messages cannot speed up the clock.
- **Health and markers** — Guests see monster health and status icons based on their own view. Revival markers track corpses underneath other items and update after pulping.
- **Pixel view** — Solo, host and guest views share the same lighting sample rules. Guest floor edges and mouse selection use the same grid to reduce targeting offsets.
- **Pickup and world settings** — Choose whether containers start expanded in Quick Pickup and the survival menu’s nearby items list. Manual choices take priority. Edit saved worlds’ real-time settings with a mouse or keyboard.
