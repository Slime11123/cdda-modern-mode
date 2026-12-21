# CDDA Modern Mode a0.8.6

## a0.8.6 · 近战轮盘、攻击预警与背包操作

- **近战轮盘**　有多种可选招式时，用鼠标中键打开轮盘。选择格挡后按住左键防御，松开结束。可用招式取决于当前武器、武术和角色条件。联机时每位玩家独立选择，房主校验并结算。
- **攻击预警**　实时模式中，怪物普通近战攻击会先显示蓄力提示，再判定命中。走路和等待不显示行动条。眩晕、击倒等招式效果按实时进度结算。
- **抓取与移动**　被抓住后仍能缓慢移动。一个抓取者使移速降至原来的四分之一，多个抓取者再按数量分摊。同一只怪物抓住多处只计一次。修复相邻玩家被抓住同一部位时互相影响的问题。
- **背包与饮用**　使用物品时可按名称或操作搜索，按类别或容器查看。放下物品支持多选。可直接饮用符合条件的容器内饮料，查看手持物品的使用操作，或继续未完成的拆解。
- **联机交互**　补充访客的随从规则管理、定向照明施工和车内控制操作。驾驶位被占用时不能直接接管，原驾驶员放开控制后可再请求。
- **镜头与中文输入**　实时 2D 视角下按住右键拖动画面，松开后回到角色。生存菜单内滚轮只缩放指针下的地图。修复中文输入法与快捷键冲突、部分中文首行文字被裁切的问题。
- **地图生成**　修复陨坑区域多层碎石重叠时无法清除松散碎石的问题，保留碎石中的物品。

升级前请备份存档。房主和访客请使用相同版本。支持局域网和 IP 直连，本包未启用 EOS 房间码。感谢 HkxgH 协助联机测试。

## a0.8.6 · Melee wheel, attack warnings and inventory controls

- **Melee** — Use the middle mouse button to open the wheel when multiple techniques are available. Select a block and hold the left mouse button to guard. Each player chooses independently. The host validates the choice against the character and weapon.
- **Real-time combat** — Ordinary monster melee attacks show a wind-up before the hit check. Walking and waiting leave the action bar clear. Grabs slow movement according to the number of attackers. Multiple limbs held by the same monster count once.
- **Inventory** — Search usable items by name or action, browse by category or container, drop multiple items, drink directly from eligible containers and resume disassembly.
- **Multiplayer** — Guests have more follower rule controls and can orient floodlights during construction. Drivers must release control before another player can take over.
- **Camera and input** — Right-drag to pan in real-time 2D and release to return. Map zoom follows the hovered canvas. Fixes cover Chinese IME shortcuts and clipped glyphs.
- **Map generation** — Overlapping crater layers can clear loose rubble without deleting its items.

Back up saves and use matching versions for LAN or direct IP. EOS room codes are disabled.
