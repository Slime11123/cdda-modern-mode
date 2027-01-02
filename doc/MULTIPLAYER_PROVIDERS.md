# Windows SDL3 multiplayer / Windows SDL3 多人联机

双方请安装启用 EOS 的同一版本。完整解压新版，保留游戏旁的 `EOSSDK-Win64-Shipping.dll`。

每间房最多 10 人，包含房主。局域网列表中的 [3/10] 表示已有 3 人在房间内，包括还在选角色的玩家。旧版房主可能只显示昵称。加入后可在玩家列表查看当前人数。

在「多人模式」保存非空昵称。使用相同的游戏版本加入房主的现代实时世界。房主选择存档并开始游戏，客机可创建角色或恢复原角色。角色和世界由房主保存。保留原本的玩家身份文件，换昵称不能替代身份文件。

开局后，访客可以从房主电脑下载存档已启用且支持传输的模组。缺少模组时，请先查看清单和大小，只对可信房主选择「下载并加入」。下载内容安装在本机用户的 mods 目录，保留已有文件。不支持传输的模组请手动安装。

| 入口 | 如何连接 |
| --- | --- |
| 局域网 | 房主在局域网入口建房。客机刷新、选房并加入。UDP 27581 只用于发现，游戏默认使用 TCP 27580 和可选的 UDP 27580。 |
| IP 直连 | 可填写 IPv4、能解析到 IPv4 的域名或原来的 `地址:端口`。地址中写了端口时，该端口优先。房主和客机可以分别关闭 UDP。 |
| EOS 房间列表 | 双方在「多人模式」保存昵称，选择「EOS 房间列表」。房主创建公开或私密房间，客机从列表选择房间或点击「按房间码加入」并输入十位房间码。私密房间也会显示在列表中，加入时需要密码。房主选好存档后开始游戏。无需填 IP 或直连端口。EOS 和直连共用角色、入场和实时同步逻辑。EOS 使用 P2P 自动检测实时通道，超时后回退到可靠传输。 |

启用 EOS 的版本启动后会自动连接，主界面右侧的「EOS 大厅」直接显示玩家列表。公共名单会合并多个大厅的玩家信息，其他大厅的玩家也能看到你的昵称和游戏状态。没有昵称时，本次游戏会使用临时昵称，可在「多人模式」保存名称进行替换。创建或加入游戏房间仍需保存昵称。主界面和房间等待阶段显示「在线」，进入单人世界后显示「单人游戏中」，房主或访客进入多人世界后显示「多人游戏中」。返回主界面后继续在线，关闭游戏后离开大厅。每个大厅最多 64 人，满员时进入下一个大厅。大厅不公开房间码或存档名。公共列表只在主界面显示，进入房间后只显示房间成员。房主和访客都需要更新，访客收到存档名并等房主进入世界后，点击「加入游戏」选择角色。

「已登录 EOS，待验证房间连接」表示登录和查询已完成。「已连接 EOS 大厅」表示已经进入公共大厅。进入具体房间请使用「EOS 房间列表」或「按房间码加入」。EOS 使用设备身份，修改昵称不能把同一设备上的第二个进程变成另一名玩家。要在同一台电脑上测试多个角色，请使用局域网或 IP 直连。

## 内网穿透

只开 TCP 隧道即可联机。要加速实时同步，再开一条 UDP 隧道。房主填本地端口，客机填隧道服务给出的公网入口。以下地址仅作示例。

| 隧道 | 房主电脑上的目标 | 客机填写的公网地址 | 公网端口 |
| --- | --- | --- | --- |
| TCP | `127.0.0.1:27580` | `game.example.org` | 58071 |
| UDP | `127.0.0.1:27580` | `motion.example.org` | 49002 |

两端勾选「启用 UDP 实时同步」。两个节点地址相同时，独立 UDP 地址可留空。公网端口仍需单独填写。穿透程序运行在另一台电脑时，隧道目标改用房主的局域网 IPv4。无需映射 UDP 27581。直连签名用于校验身份和消息完整性，内容未加密，请只邀请可信玩家。

在游戏的玩家列表查看每条连接的模式、Ping、上下行、同步频率和 TCP 待发量。混合连接还会显示 UDP 丢包与抖动。只看到 TCP 时查看同一处的回退原因。UDP 超时后自动重试，各玩家互不影响。空闲时同步频率会降低。局域网搜不到房间时可改填房主局域网地址。

## English

Rooms allow up to 10 people including the host. A LAN entry marked [3/10] has three members, including players still choosing characters. Older hosts may show only a name. Check the player list for the current count after joining.

Save your player name and use matching versions and mods. Choose LAN to discover hosts on UDP 27581 or Direct IP for IPv4 or DNS names. The host selects a modern real-time save. Keep your local identity files to resume your character.

Once the host starts the game, guests can download supported mods enabled in that save from the host’s PC. Review the missing mods and sizes before selecting Download & join. Only download from a trusted host. Downloads go into your user mods folder and keep existing files. Install unsupported mods manually.

On EOS-enabled builds, the game automatically joins the EOS lobby at startup. Your saved nickname is visible in the lobby. New players use a temporary nickname until they save a name in Multiplayer. Save a name before creating or joining a game room. Each lobby holds up to 64 players. The public roster combines multiple lobbies, so players in other lobbies can also see your nickname and play status. Menus and waiting rooms show Online. Entering a world changes this to Single-player or Multiplayer. Returning to the title keeps you online until you exit. The public roster excludes room codes and save names. The public panel appears only on the title screen. Rooms show their own members. Update both PCs. Once the save name appears and the host enters the world, select Join game and choose a character.

Use the same EOS-enabled build on both PCs. Keep `EOSSDK-Win64-Shipping.dll` next to the game. Save a nickname in Multiplayer and choose EOS Rooms on both PCs. The host creates a public or private room. Guests select it from the list or choose Join by code and enter the ten-character code. Private rooms appear in the list and require a password to join. EOS and direct IP share character, admission and motion handling. EOS automatically tests its P2P motion channel and falls back to reliable delivery on timeout. Changing your nickname does not change your device identity. Use LAN or direct IP for multiple players on one PC.

Direct IP requires TCP only. For hybrid mode enable UDP on both ends. Map TCP and UDP to their respective host ports (both default to 27580). For example, forward TCP `game.example.org:58071` and UDP `motion.example.org:49002` to the same local port using separate tunnels. Enter public ports on the joining client. An inline port overrides the corresponding field. Leave the UDP address empty to reuse the TCP hostname. Keep discovery local. Direct traffic is signed and unencrypted. Play with trusted peers.

The in-game player list shows transport and traffic per connection. If authenticated UDP replies stop, gameplay continues on TCP while probes retry. EOS uses its own transport.
