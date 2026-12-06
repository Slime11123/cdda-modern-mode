# SDL3 俯视右键动态室内透视修复记录（2026-11-22）

修改仅位于 `CDDA-0I-FP3D-SDL3`。没有修改 SDL2 旧目录、用户存档或 AGENTS.md，没有提交或上传。工作树已有大量其他修改，本次在其基础上做局部编辑。

## 根因

1. `fp3d_compositor::tick()` 原先只更新 `reveal_visible_interiors` 布尔值。按住右键后，鼠标从 A 房间移到 B 房间不会改变这个值，因此不会据鼠标目标更新遮挡。
2. `capture_impl()` 的拖动分支扫描整个当前楼层，把原版视野可达的所有室内格子并入屋顶剔除区域。它没有“当前鼠标房间”的概念，结果是多个房间同时被切开。
3. 原有 `pointer_tile()` 先拾取模型表面，可能先命中屋顶或其他楼层。这条路径适用于物体选择，不能直接作为室内透视的房间种子。
4. 原有房间搜索使用包含家具的 `map::passable()`，书柜等家具会截断房间；开门则可能让搜索跨越房间边界。
5. 用户复测发现初版仍无法查看隔墙房间：初版误把原版实体清晰可见性作为建筑区域种子的门槛。结构透视需要允许选择已加载的室内结构，原版可见性应继续限制物品、NPC 和怪物，而非禁止抬起屋顶。
6. 初版每次目标格变化都使原版主地图界面失效，进入 `prepare_view()` 和完整多层场景采集；右键移动事件又落入原版 `MOUSE_MOVE`/liveview 重画；悬停射线还会扫描场景。三条路径叠加，导致拖动时卡顿。

## 修改文件及关键函数

| 文件 | 本次修改 |
| --- | --- |
| `src/fp3d_camera.h`、`src/fp3d_camera.cpp` | 新增共享 `pointer_floor()`，按实际透视约定求鼠标射线与指定楼层平面的交点。 |
| `src/fp3d_compositor.cpp` | `tick()` 每 16ms 计算鼠标目标，直接更新快照的局部区域；不再使原版地图界面失效。`process_event()` 消费右键拖动的移动事件；`pointing_target()` 拖动时暂停悬停拾取；`reset_pointer_room()` 清除绘制掩码。`contents_generation` 区分原版内容发布和相机遮挡变化，避免后者重扫贴图资源。 |
| `src/fp3d_snapshot.h`、`src/fp3d_snapshot.cpp` | `update_pointer_room()` 复用原有局部拓扑算法；`cutaway_room` 仍归现有快照所有，成员改用集合查询。实时相机保留完整几何，`cutaway_column()`、`hidden_by_cutaway()` 提供共享遮挡判定。 |
| `src/fp3d_gpu_world_qa.h`、`src/fp3d_targeting.cpp` | 现有绘制和拾取使用同一掩码跳过上层遮挡，恢复时直接重新使用原有几何。实体信息继续受原版可见性约束。缓存与直接几何路径均按相机方向降低近侧边界实体墙；物理屋顶仍用于日光遮挡判定。 |
| `src/game.cpp` | 仅同步实时相机遮挡流程的注释，保留已有其他改动。 |
| `tests/fp3d_camera_test.cpp` | 旋转、缩放、宽高比和楼层平面投影往返检查。 |
| `tests/fp3d_snapshot_test.cpp` | 单目标、多房间、开门边界、家具、恢复、缓存失效、走廊上限、Z=0/1/4、街面和区域外高层保留、隐藏物品/怪物和地图记忆检查。修正旧多楼层测试把无需修改的空气格误认为设置失败的问题。 |
| `tests/fp3d_cell_index_test.cpp` | 检查近侧/远侧墙、摄像机转向、缓存与直接几何一致性，以及解除透视后的墙高恢复。 |
| `tests/fp3d_save_compat_test.cpp` | 新增显式运行的真实 SDL3/Direct3D 12 回归：只发布一次场景，驱动右键事件，在现代/经典控制两种模式下验证 A→B→释放、菜单和失焦后的画面恢复，且不消耗游戏时间。 |

## 新流程

1. 保留原有右键点击与拖动的区分：移动达到原有阈值且按住至少 180ms 后进入拖动；短点击仍交给原来的次选操作。第一人称右键路径和 2D 相机手势保持原有分工。
2. 拖动时，用当前摄像机实际姿态、视口比例和鼠标 NDC 坐标，投影到当前查看楼层的地面平面。当前查看楼层沿用现有架构，为角色所在 Z-level；不根据屋顶交点猜测楼层。相机平移、旋转和缩放后，即使鼠标不动也重新计算。
3. 结构目标必须在已加载地图内、属于当前楼层室内，且角色未失明；不再要求角色隔墙看见种子格。搜索依据 `is_outside()`、原版地形标志、门窗和地板；家具不阻断房间连通性，开门仍作为房间边界。
4. 普通封闭小房间使用连通区域；搜索限定在种子周围半径 8 格、最多 17×17 的局部窗口，避免长走廊或大厅扩展到整栋建筑。只向四邻搜索，外围墙角仅加入屋顶列，不进行对角穿越。
5. 默认区域仍使用原有 `over_avatar_region`；鼠标选择有效时，由当前房间的列集合替换默认区域。实时相机快照保留完整几何，只在现有绘制/拾取阶段使用共享掩码抬起当前层上方的遮挡和必要天花板。当前层地板、下层街面及区域外高层结构保留。原版参考快照继续使用原有剔除路径。物理屋顶和原有 `cutaway_ceiling` 仍参与光照遮挡。
6. 渲染阶段只降低面向摄像机、且只有一侧邻接目标室内的边界实体墙。区域内部的柱子、隔墙保留全高，门窗、家具和物品继续走原来的绘制路径。未增加透明通道或修改深度测试、着色器和楼层预算。
7. A→B 切换时替换区域，不合并旧区域；鼠标到室外或无效位置时恢复默认遮挡。释放、失焦、输入上下文变化、视角切换、模式恢复和渲染器释放都会清除目标状态。区域变化只更新呈现版本，不触发完整地图采集。
8. 同一普通房间内移动不改变绘制区域；局部拓扑检查使地形编辑后的缓存失效。大连通区域的搜索量仍有固定上限。拖动不修改场景单元、几何版本及地形索引，不重扫贴图资源；模型缓存和常驻实例分页沿用原有路径。
9. 本次不写入视野、探索或地图记忆。俯视快照发布物品和生物时始终要求原版清晰格可见性，生物仍须通过原有个体可见性检查，因此切换掩码无需重新读取实体。第一人称继续使用原有规则。

## 构建和验证

- 构建目录：外层 `build/p6-sdl3`；`cataclysm-tiles` 和 `cata_test-tiles` 均构建成功。
- 初次修复游戏产物 SHA256：`54C584325E0FC6FDE055514774D6DBA490CB8A6ABA8C7375117DF5364DB5901D`。用户复测后的最终构建 SHA256：`5869349CF38BE7CC41B354F20125A46CCB40C57CC3B21DE29A2D7AE37ED812AE`；位置仍为外层 `build/p6-sdl3/src/cataclysm-tiles.exe`。
- 相关回归筛选为 `[fp3d][snapshot],[fp3d][camera],[fp3d][overhead],[fp3d][multilevel],[fp3d][static_floor_cache],[fp3d][input],fp3d_character_save_restores_its_view_mode_after_renderer_restart`。固定随机种子 `22311`；最终 50 个用例、24,481 条断言全部通过，退出码 0。结果见外层 `build/p6-sdl3/room-cutaway-related-tests.log`。
- 真实 SDL3 / Direct3D 12 初始化和角色存档视角切换已执行；日志确认 `renderer=gpu, driver=direct3d12`。
- 全量筛选 `[fp3d],fp3d_character_save_restores_its_view_mode_after_renderer_restart`：218 用例中 208 通过、10 失败；39,110 条断言中 26 条失败。日志：外层 `build/p6-sdl3/room-cutaway-tests.log`。
- 对本次涉及的已跟踪源码执行 `git diff --check`，通过。

### 用户复测后的最终验证与部署

- 重建游戏与测试程序成功。最终相关筛选在原有筛选上加入 `fp3d_right_drag_live_gpu_switches_rooms_without_a_native_redraw`；随机种子 `22311`，53 用例、25,636 断言全部通过，退出码 0。日志为外层 `build/p6-sdl3/room-cutaway-followup-tests.log`。
- 真实 SDL3/Direct3D 12 窗口只发布一次完整场景，分别运行现代与经典控制模式；右键 A→B→释放、菜单重置和失焦重置均通过画面像素比较，角色 moves 与游戏时间不变。对照图为 `build/p6-sdl3/room-cutaway-gpu-evidence/comparison.png`，原始 BMP 保留为验证证据。
- 17,469 单元测试场景中，单次完整采集 26.6601ms；300 次局部房间更新共 7.8352ms，约 0.0261ms/次。计时只覆盖区域更新，不代表实际游戏整帧性能。另有断言验证场景单元数量、分配地址、几何版本及地图记忆均不因这些更新改变。日志为 `build/p6-sdl3/room-cutaway-followup-timing.txt`。
- 已将最终构建的精简运行副本部署到 `runtime/p6-sdl3/cataclysm-tiles.exe`。准备副本及部署文件 SHA256 均为 `51C16D09E5DF1D377EB0D0851E35E26659E6E6D0679AEACC80DAD33DB27BCDC0`，48,815,510 字节。`启动SDL3.cmd --check` 通过。
- 上一版 EXE 和启动器备份为外层 `build/p6-sdl3/rollback-room-cutaway-fast-ae96c442e0a6407c898385620d0577de/`；保留 DLL、资源、存档和设置。本轮没有重新运行已知有失败的全量筛选，也未声称修复下述其他问题。

## 未解决事项与复现

全量测试仍有以下 10 项失败，涉及本次没有修改其实现的模块；未制作任务开始前的完整二进制基线，因此不把它们统称为已经证实的历史失败：

```text
fp3d_chainlink_gates_have_hollow_open_and_closed_models
fp3d_hold_interact_lists_only_actions_for_the_aimed_target
fp3d_furniture_capture_items_and_revalidation_follow_native_visibility
fp3d_furniture_parts_fit_their_tiles_and_display_surfaces
fp3d_recipe_details_match_native_time_skills_and_proficiencies_without_a_turn
fp3d_batch_preview_uses_native_time_and_requirement_scaling
fp3d_object_context_contains_object_actions_and_never_npc_commands
fp3d_construction_preview_rechecks_native_requirements_without_side_effects
fp3d_construction_ghost_uses_completed_terrain_without_building_it
fp3d_concrete_ramp_ghost_and_native_completion_keep_upper_links_separate
```

从 SDL3 源码根目录执行测试程序，传入上述任一完整用例名称、`--rng-seed 22311 --drop-world` 和独立的 `--user-dir`，即可复现。运行环境 PATH 需要包含 SDL3 运行目录及现有 UCRT64 工具链 DLL 目录，并设置 `CDDA_FP3D=1`。

初次验证曾因全量测试失败暂停部署，随后按用户要求部署第一版（运行副本 SHA256 `CA907645F8C36C354F12630D2CD111B5AF95FBE7B1C37315858003D87BE100F0`）。用户复测报告“没有显示内部结构且卡顿”后，又完成上述修正与最终部署。最早运行程序的备份仍位于外层 `build/p6-sdl3/rollback-room-cutaway-38282bfbd948479f8ad9667f0e9b89b9/`。

尚未对真实玩家存档逐场景进行人工画面和鼠标操作验收。人工复查应包括：单间和相邻房间、开关门和书柜、走廊边界、二层及四楼、靠地图边缘、拖动时旋转/缩放、A→B→室外→释放、失焦/菜单/F6/换存档，以及第一人称右键射击和两套 UI。自动测试已覆盖相应核心坐标、区域、几何、输入和存档逻辑，但不能替代这些人工操作。当前楼层以角色 Z 为准；没有添加独立的鼠标选层功能。

测试均使用外层 `build/p6-sdl3/room-cutaway-test-user` 和 `--drop-world`，测试世界由测试程序自动清理。删除剩余临时用户目录的操作被自动审批拒绝，因此保留该小目录及必要构建/测试日志，不触及正式用户资料。


## 普通移动卡顿回退修正

用户复测指出普通移动严重卡顿。运行日志显示开阔场景每步 capture_ms 约 102–109ms，室内只需约 4–7ms，随可见格数增加而恶化。

根因是上一轮把 native_tile_visible() 扩展到所有俯视采集的 native_visible 格子，即使空地没有任何实体也调用。该函数的 Character::sees → map::pl_sees 会计算角色视觉阈值，涉及装备、附魔和肢体分数，随后还重复求格子表观光照。角色每次移动都会重新采集，因此产生大批无意义的逐格开销。

本轮仅修改 src/fp3d_snapshot.cpp/.h、tests/fp3d_snapshot_test.cpp、tests/fp3d_save_compat_test.cpp 及本文档：把严格检查移入 capture_sprites()，先以现有格子数据检查是否有生物、物品或场，再对候选保持完全相同的原版可见性检查；相邻交互格继续保留其原可见性门槛。新增 entity_visibility_checks 计数，测试确定一件物品所在场景每次只做一次候选检查，与 52,272 个几何单元无关。不修改实体可见性规则、屋顶结构、Z-level、阴影或 GPU 资源架构。

同一 24 次位置更新、固定种子 22311 的对照：

|指标|修改前|修改后最终相关测试|
|---|---:|---:|
|采集平均耗时|86.8498ms|8.03065ms|
|采集含遮挡平均耗时|95.5698ms|16.1172ms|
|prepare_view 平均耗时|3.42215ms|3.89475ms|

首次修正单独运行采集均值 17.032ms，最终相关测试运行 8.03065ms；运行状态和热缓存影响绝对值，不把结果当作玩家存档整帧帧率。所有测试只用隔离测试世界。

相关回归共 54 用例、25,808 条断言通过。新增 16 次实际 SDL3/Direct3D12 位置更新和提交，经典控制 prepare/publish 平均 18.2207ms、绘制加 GPU 等待平均 8.32075ms、最慢总步 29.6081ms；现代控制对应 18.3044ms / 8.44057ms / 29.7011ms。此路径未推进怪物 AI 和完整游戏回合，不能代表拥挤玩家存档的全部移动成本。

日志与证据位于外层 build/p6-sdl3：movement-before.txt、movement-before-tests.log、movement-after.txt、movement-final.txt、movement-final-tests.log、movement-gpu-final.txt、movement-fix-final-build.log。补充鼠标悬停时的 GPU 测试先后因窗口没有获得实际键盘焦点而停止在前置检查；没有绕过该断言或把失败计为通过。测试端把原有固定 100ms 等待改成最多 2 秒等待实际焦点。

用户明确选择先部署已通过的修正版。已部署运行副本 SHA256：70F3057CB535068ECED5A0143DC9C9A245C162DBDCAE6B74918511CF8638F178，48,792,576 字节；准备副本与部署文件校验一致，启动SDL3.cmd --check 通过。此前运行程序及启动器备份在 build/p6-sdl3/rollback-movement-fix-797ae2123a6441dda43e18143168f539/。没有更改用户存档、配置、SDL2 或 AGENTS.md，没有提交/上传。构建和测试日志、性能证据及回退副本保留供复查，本轮没有另建临时玩家世界目录；复用原有隔离测试目录，测试以 --drop-world 自动清理其世界。
