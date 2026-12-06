# 3D 怪物/NPC 动态贴图、显示大小与悬停信息优先级（2026-11-22）

本次改动只涉及 `CDDA-0I-FP3D-SDL3`。目标：恢复 3D 视角中怪物/NPC 的原版待机动画，
把怪物与 NPC 的 3D 显示尺寸默认缩到 80%，并把鼠标悬停信息的优先级改为
“可见怪物/NPC > 地面物品 > 地形/家具”。

## 1. 动态贴图为什么在 3D 里不动

调查结论（源码是唯一依据）：

- 2D 路径（`src/cata_tiles.cpp:3080` 附近）在 tile 带 `"animated": true` 时，
  用 `( steady_clock 毫秒 / 17 + 位置哈希 ) % 总权重` 得到 `loc_rand`，再用它调用
  `weighted_int_list::pick( loc_rand )`。**权重就是该帧停留的 17 ms tick 数**，
  帧序列本身取自 tileset 的 `fg`/`bg` 加权列表。
- 3D 路径原来只调用 `fp3d_materials::choose_sprites( tile, id )`，
  即 `fg/bg.pick( stable_seed( image.id ) ).front()`：种子是固定的，
  于是每条动画永远停在同一帧，看起来“不播放”。
- 帧数据本身存在。当前 `MSX++UnDeadPeopleEdition` 的 `normal_monsters.png`
  有 49 条动画怪物（`mon_bee`、`mon_shrimp` 态、`mon_zombie_pupa*`、`mon_vortex`、
  `mon_shifting_mass` 等，4～16 帧，`fg` 为 `[{weight, sprite}, …]`）。
  `normal_character.png`（NPC 与角色）没有动画条目。

## 2. 实现方式（不新增渲染系统）

`src/fp3d_materials.{h,cpp}`：

- `choose_sprites_at( tile, loc_rand )`：与 2D 完全相同的加权列表选择，
  只是把种子换成原生 tick 偏移。
- `sprite_frame_sources( image )`：把一条可见精灵的帧序列解析出来
  （`key:N` / tick 偏移 / 权重）。只有 1 帧时退回原来的静态 key，
  所以没有动画素材的 tileset 行为不变。
- `prepare()`：为动画精灵把**每一帧都登记成图集里的一个 64px 槽位**
  （`key:0 … key:N-1`），并用 `paint_sprite( …, frame_lock, loc_rand )`
  按帧绘制，bg/fg 与装备叠加一次合成；基础 key 指向第 0 帧槽位，
  槽位被回收时退化为静态图而不是紫色方块。
- `sprite_frame_uv( image, now_ms, phase )`：按 `( now_ms / 17 + phase ) % 总权重`
  选帧，返回该帧的图集 UV。`phase` 取精灵位置哈希，同类多只不会同频闪烁。
- `sprite_animation_gpu()` 供 QA/回归使用，语义与 `field_animation_gpu()` 对齐。

渲染侧（`src/fp3d_gpu_world_qa.h`）：`draw_world_sprite()` 不再查询静态 key，
改为查询当前帧 UV。帧切换只是实例上的一个 UV 矩形变化，**不读盘、不上传纹理、
不重建场景**，实例合并与批次逻辑保持原样。速度由挂钟决定（17 ms/tick），
所以与帧率无关，也不触碰回合制逻辑。

不支持的形态：单条 tile 同时声明 `rotates` 又有多帧动画时，3D 仍取
`front()`（旋转 0），与改动前一致；装备/状态叠加图层保持稳定 pick，
不随身体帧播放（UndeadPeople 的 NPC 叠加图本身没有动画）。

## 3. 怪物 / NPC 显示大小

- 新增两个游戏选项（`src/options.cpp`）：`FP3D_MONSTER_SCALE`、`FP3D_NPC_SCALE`，
  范围 50–130，默认 80，随原版 options.json 保存。
- F5「模式设置 → 画面模式 → 角色与怪物大小」两个滑条（`src/fp3d_input.cpp`），
  修改即自动保存。
- `fp3d_snapshot::sprite` 新增 `display_scale`；`describe_creature()` 按种类写入。
  **只缩放绘制用的 quad 高度**，quad 从脚底向上升起，因此保持贴地、居中对齐、
  长宽比与各帧尺寸一致，状态图标也按缩放后的高度贴边。
- `image.height` 仍是原生高度：拾取、交互距离、攻击/瞄准判定、碰撞、
  2D 比例和一切游戏规则都不随显示选项改变。玩家自己在上帝视角的身体保持原生大小
  （本需求只针对怪物与 NPC）。

## 4. 悬停信息优先级

- `fp3d_targeting::ray()`：跟随光标的精灵不再被**它自己脚下的地面/天花板/同格矮家具**
  遮挡（`nearest_opaque` 现在记录所在格）。仍然会被真正的遮挡物挡住：
  墙、门、窗、关闭的车体、其他格的实体地形，以及**储物家具**（柜子里的怪物/NPC
  照旧不穿柜显示）。物品的判定与改动前完全等价。
- `fp3d_hud::inspect()`：生物信息排在前面——名字、原版血量条
  （`monster::get_HP_Bar` / `get_hp_bar`）、原版态度
  （`monster::get_attitude` / `npc_attitude_name`），然后是脚下的物品，
  最后才是地形/家具/遮蔽等次级信息。只使用玩家本来就能看到的接口，不泄漏数据。
- **2026-11-22 追加修复（“悬停不显示怪物描述”）**：原来只有射线本身判成
  `kind::creature` 时才描述生物。实测中射线经常落在**生物所在的格子**上
  （脚部 / 矮家具 / 陡角度），面板就只剩地形文字，看起来“怪物描述没生效”。
  现在 `inspect()` **不再看 target 类型**：只要该格上站着玩家能看见的生物，
  就先描述生物，再补地形/家具；可见性判定改用与 3D 快照相同的
  `Creature::sees( here, critter, true )`（忽略光照，因为 3D 已经把这个生物画出来了），
  并用 `creature_at( position, true )` 允许幻觉怪。地形 / 物品 / 车辆文字仍然要求
  该格 `CLEAR`，所以黑暗里的地板、家具描述行为不变。
- `fp3d_compositor.cpp`：`pointing_target()` 增加约 2 px 的鼠标死区，
  避免格子边界上反复切换；`target_details()` 在指针查询瞬断时保留上一帧结果
  200 ms，避免面板闪烁，随后立即清除，不残留旧信息。设置
  `CDDA_FP3D_HINT_DEBUG=1` 时观察面板会多一行 `hint t=<类型> who=<生物> sees=<0/1>`，
  仅用于 QA 定位。

## 5. 验证

- 新增单元测试：
  - `fp3d_sprite_animation_follows_native_frame_weights`（tick → 帧映射、回绕）
  - `fp3d_sprite_animation_keeps_every_native_frame_in_the_atlas`
    （两帧各自成槽、UV 不同、17 ms 步进、相位错开、静态精灵单帧）
  - `fp3d_hover_prefers_a_visible_creature_over_the_tile_below_it`
    （仰俯角 30/40/45 命中生物；60° 看地面时仍是地形）
  - `fp3d_hud_describes_the_visible_creature_under_the_pointer`
    （生物 → 名字 / 血量条 / 态度排在描述之前）
  - `fp3d_reticle_on_a_monster_describes_that_monster`
    （快照 → 射线 → 面板的完整链路，0/10/20/30/45 度都点名）
  - `fp3d_hud_names_the_monster_even_when_the_pick_landed_on_its_tile`
    （**本次回归的核心用例**：target 是地形、但格子上站着怪 → 仍然先显示怪物）
- `cata_test-tiles "[fp3d]"`：211 例 / 27 条断言失败。
  这些失败项全部位于制作详情、建造预览（中文串）、家具模型数据、
  chainlink 数量、蓝图幽灵等与本改动无关的子系统，属本工作树既有失败；
  其中床上的物品拾取两项已用“回退本次改动”对照实验确认改动前即失败。
  本改动没有新增失败。
