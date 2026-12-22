# CDDA Modern Mode a0.8.7

## a0.8.7 · 长柄武器、窗帘窥视与联机 NPC 对话

- **长柄武器**　实时制下，单击左键近战，按住右键架起武器后点按或按住左键突刺。回合制第一、第三人称下，右键瞄准，左键突刺，再按右键或 Esc 取消瞄准。准星会提示目标过远或路径受阻，命中反馈只发给攻击者。
- **招式轮盘与 HUD**　每页保留普攻，另列最多三种招式。点击圆心或滚动滚轮翻页。可在界面设置中调整攻击模式、交互提示和其他玩家标志。
- **投掷与引信**　石块、专用投掷武器和部分爆炸物可用瞄准操作投掷。实时制下，已点燃的投掷物在重新瞄准和投出后沿用原来的倒计时。手持物品卡片也能打开使用菜单。
- **门窗与视野**　窗扇和窗帘分别操作。隔着合上的窗帘窥视时，角色留在原地。按 Esc 或点击左上角的 × 恢复视角。
- **联机移动与地图**　访客进入深水前可确认或留在岸上。修正步行上下坡、错位地铁楼梯、井盖及楼梯按钮的交互问题，改善客机墙体、下水道和相邻图块的衔接。
- **3D 画面与光影**　修正屋顶排水沟的高度和连接方向。Iris 在天空采样条件不变时复用上次结果，减少重复计算。
- **NPC 对话**　联机访客可在房主允许时使用 AI 自由对话。修复 NPC 交付装备时的接收者和回执显示问题，避免访客对话影响房主界面。

### 联机 AI 对话的费用与隐私

联机 AI 对话使用房主的 API，消耗房主的额度。访客输入的对话和房主勾选的游戏信息会发给房主的服务商。房主可在 **F5 → API 设置** 关闭「多人模式下允许其他玩家附近的 NPC 进行 AI 对话」。此时访客不能使用 AI 自由对话，NPC 自主聊天仅限房主附近。原版对话仍可使用。

升级前请备份存档。房主与访客请使用相同版本。本包支持局域网和 IP 直连，未启用 EOS 房间码。

## a0.8.7 · Reach weapons, curtain peeking and multiplayer NPC dialogue

- **Reach weapons** — In real time, left-click for a close attack or hold right mouse and tap or hold left mouse to thrust. In turn-based first- and third-person views, right-click to aim, left-click to thrust, and right-click again or press Esc to cancel. The reticle indicates range and obstructions. Hit feedback goes to the attacker.
- **Technique wheel and HUD** — Each page keeps the normal attack and up to three techniques. Click the center or scroll to change pages. Customize attack mode, interaction hints and other player markers.
- **Throwing and fuses** — Aim to throw rocks, dedicated throwing weapons and supported explosives. In real time, aiming again or releasing a live explosive preserves the countdown. The main-hand card now offers item actions.
- **Windows** — Operate curtains separately from the sash. Peek without moving the character, then press Esc or click the top-left × to return.
- **Movement and maps** — Guests can decline deep-water entry. Fixes cover ramps, offset subway stairs, manhole covers, stair prompts and connected terrain on guest maps.
- **Rendering** — Corrected rooftop gutter height and connections. Iris reuses sky sampling inputs when the relevant scene data has not changed.
- **NPC dialogue** — Guests can use AI dialogue when the host allows it. Equipment handovers and receipts follow the player in the conversation.

### Multiplayer AI usage and privacy

The host pays for AI requests. Guest dialogue and the game context selected by the host go to the host’s API provider. Under **F5 → API Settings**, disable “Multiplayer: allow AI dialogue near guests” to turn off guest free dialogue and limit autonomous chatter to the host’s area. Standard NPC dialogue remains available.

Back up saves and use matching versions for LAN or direct IP. EOS room codes are disabled.
