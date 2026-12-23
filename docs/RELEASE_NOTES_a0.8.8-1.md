# CDDA Modern Mode a0.8.8-1

## a0.8.8-1 · Windows 长路径与联机加入修复

修复 Windows 下安装目录过深时部分配方等 JSON 文件读取失败的问题。联机加入失败时，游戏会提示具体原因。

- **数据差异**　如果本机与房主的世界规则、游戏数据或模组内容不同，客机可在阅读提示后选择继续加入。差异仍可能导致物品或操作不同步，建议双方使用相同版本和模组。
- **兼容性检查**　联机协议或角色存档格式不兼容、缺少必需模组、数据读取不完整时仍会阻止加入。缺少模组时会显示模组 ID。
- **重连**　确认只对本次收到的房间规则生效。规则变更后不会沿用旧确认自动重连。房主仍会核对当前规则和角色选择。
- **长路径**　单机和联机读取长路径 JSON 时绕过可能超长的磁盘缓存路径。联机核对文件内容时也支持 Windows 长路径。

## a0.8.8-1 · Windows long paths and multiplayer joining

Fixed failures to read JSON files such as recipes in deeply nested Windows installations. Guests now get a specific explanation when they cannot join a room.

- **Data differences** — Guests can review a warning and continue if world rules, game data or mod contents differ. Items or actions may fall out of sync. Use matching versions and mods where possible.
- **Compatibility** — Incompatible protocols or character save formats, missing required mods and unreadable data still prevent joining. Missing mods are identified by ID.
- **Reconnection** — Confirmation applies only to the rules offered. Changed rules prevent automatic reconnection with an old confirmation. The host still checks the current rules and character selection.
- **Long paths** — Solo and multiplayer JSON loading bypasses the longer disk cache path for extended Windows paths. Multiplayer data checks also support long paths.
