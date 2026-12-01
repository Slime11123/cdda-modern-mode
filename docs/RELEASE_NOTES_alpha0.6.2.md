# CDDA Modern Mode — Alpha 0.6.2

Alpha 0.6.2 follows Alpha 0.6.0 directly; 0.6.1 is skipped. Windows x64 experimental pre-release, SDL3 / SDL GPU (Direct3D 12).

## 1. Cataclysm Iris — ready to use

- The game now includes a private shader compiler runtime. No separate Python installation, compiler installation, environment variables, or CMD launcher are needed.
- Put an independently downloaded compatible shaderpack ZIP in shaderpacks/ and select it in the existing shaderpack settings. First-time compilation runs automatically. Python and compiler console windows are hidden on Windows.
- Shaderpack compatibility remains experimental; this is not Minecraft Iris itself, and shaderpacks are not included.

## 2. Much faster shader cache

- Native C++ fast path reuses validated DXIL, reflection metadata and preprocessor macro results without spawning the compiler when the cache is valid.
- Cache keys include effective shader sources, options, compiler runtime and supported device features. Corrupt or obsolete cache entries are rebuilt.
- Local Photon v1.4 development test: shader preparation 16.431 s for the first fast-index build, 0.256 s on reuse (85/85 stage cache hits, zero shader compiler calls). Both tests submitted a GPU frame. Whole game-to-frame times were 22.31 s and 15.30 s. These are measured development results on one machine, not a universal loading-time guarantee.
- GPU pipelines and world resources still require initialization.

## 3. Lighting and rendering fixes

- Direction-dependent surface skylight sampling for exterior walls, doors, windows, furniture and related solid models, without raising global exposure.
- Avoid cross-tile atlas mip sampling that produced visible terrain seams at a distance.
- Isolate camera history during F6 transitions to reduce sky artifacts and stale scene silhouettes.
- Restore actors to the Iris material/depth rendering path; vehicle roof geometry participates in actor occlusion.
- These fixes target identified rendering defects; exhaustive visual and hardware validation remains outstanding.

## 4. Other changes

- Improvements to the live title-menu demo and loading behavior, menu controls and 2D context actions for stairs/downspouts.
- Additional regression cases and miscellaneous fixes.

## Installation

Extract the complete Windows x64 ZIP, then double-click cataclysm-tiles.exe. Keep the iris/ directory and runtime DLLs beside the game. No shaderpacks are bundled. Back up saves before upgrading. Compatible D3D12 graphics hardware and drivers are required for experimental 3D shaderpacks. Keep the original settings UI. Full shaderpack parity, all tilesets, old saves and diverse GPUs are not yet verified.

## 简体中文

Alpha 0.6.2 直接接续 0.6.0，跳过 0.6.1。Windows x64 实验性预发行版，沿用 SDL3 / SDL GPU（Direct3D 12）架构。

### 一、Cataclysm Iris 开箱即用

- 游戏自带独立光影编译运行库，无需玩家安装 Python、编译工具、配置环境变量或使用 CMD。
- 将自行下载的兼容光影包 ZIP 放入 shaderpacks 文件夹，在原有光影设置界面选择即可自动编译和加载。
- 修复光影编译时反复弹出 Python 控制台窗口的问题。
- 光影兼容仍处于实验阶段，不捆绑第三方光影包。

### 二、着色器快速缓存

- C++ 直接读取通过校验的 DXIL、反射信息和宏预处理缓存，避免重复启动编译进程。
- 自动检测光影源码、参数、编译工具与设备特性变化，损坏或失效的缓存自动重新建立。
- Photon v1.4 本地开发测试：着色器准备阶段从 16.431 秒降至 0.256 秒，85 个着色器全部命中缓存，重复着色器编译调用为 0。两次均完成 GPU 帧提交；包含世界加载及 GPU 初始化的总耗时分别为 22.31 秒和 15.30 秒。此为单机测试结果，不保证所有设备达到同样速度。

### 三、光照与画面修复

- 墙体、门、窗框、家具等实体表面按朝向采样天空光，改善环境明亮而模型异常发黑的问题。
- 修复远距离地块纹理跨图集采样造成的接缝。
- 隔离 F6 切换视角期间的历史帧，减少天空黑块及残影。
- 恢复玩家、NPC、生物的光影材质及深度渲染，车顶模型参与角色遮挡。
- 上述修复针对已定位的渲染缺陷，仍需进一步实机画面验收。

### 四、杂项更新

- 优化主菜单动态背景、加载流程及菜单操作。
- 改进 2D 现代模式楼梯与水管上下爬的交互。
- 补充回归测试及其他问题修复。

完整解压 Windows x64 ZIP 后直接双击 cataclysm-tiles.exe，保留 iris 文件夹与运行库。升级前备份存档。实验性 3D 光影需要支持 D3D12 的显卡与驱动。保留原有光影设置界面。
