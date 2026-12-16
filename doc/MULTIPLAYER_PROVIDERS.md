# Windows SDL3 multiplayer / Windows SDL3 多人联机

a0.8.0 Windows 玩家包支持局域网和 IP 直连，未启用 EOS 房间码。

每间房最多 10 人，包含房主。局域网列表中的 [3/10] 表示已有 3 人在房间内，包括还在选角色的玩家。旧版房主可能只显示昵称。加入后可在玩家列表查看当前人数。

在「多人模式」保存非空昵称。加入与房主版本、模组一致的现代实时世界。房主选择存档并开始游戏，客机可创建角色或恢复原角色。角色和世界由房主保存。保留原本的玩家身份文件，换昵称不能替代身份文件。

| 入口 | 如何连接 |
| --- | --- |
| 局域网 | 房主在局域网入口建房。客机刷新、选房并加入。UDP 27581 只用于发现，游戏默认使用 TCP 27580 和可选的 UDP 27580。 |
| IP 直连 | 可填写 IPv4、能解析到 IPv4 的域名或原来的 `地址:端口`。地址中写了端口时，该端口优先。房主和客机可以分别关闭 UDP。 |
| EOS（需单独配置构建） | 用 EOS 房间码加入。沿用 EOS 传输及统计，不套用直连端口。 |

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

Save your player name and use matching versions and mods. Choose LAN to discover hosts on UDP 27581, Direct IP for IPv4 or DNS names, or use a separately configured build for EOS codes. The a0.8.0 Windows release has EOS disabled. The host selects a modern real-time save. Keep your local identity files to resume your character.

Direct IP requires TCP only. For hybrid mode enable UDP on both ends. Map TCP and UDP to their respective host ports (both default to 27580). For example, forward TCP `game.example.org:58071` and UDP `motion.example.org:49002` to the same local port using separate tunnels. Enter public ports on the joining client. An inline port overrides the corresponding field. Leave the UDP address empty to reuse the TCP hostname. Keep discovery local. Direct traffic is signed and unencrypted. Play with trusted peers.

The in-game player list shows transport and traffic per connection. If authenticated UDP replies stop, gameplay continues on TCP while probes retry. EOS uses its own transport.
