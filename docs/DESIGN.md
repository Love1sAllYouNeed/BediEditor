# BediEditor 设计文档

游戏内世界编辑器：把 BedrockMap（github.com/bedrock-dev/BedrockMap）的核心能力移植到
Minecraft 基岩版游戏内界面，基于 LeviLamina Client 原生模组。

版本基线：Minecraft Bedrock 1.26.60.x，LeviLamina Client 26.60.x，Windows x64。
参照模组：amatouhake/Lamium（客户端模组工程与 SDK 打包方式）、CoralFans-Dev/CoralMap（ImGui + DX11 钩子）。
格式参照（仅参考文档与格式定义，重新实现，不复制 AGPL 代码）：bedrock-dev/bedrock-level 的
`docs/BedrockLevelFormat.md` 与 BedrockMap 的 `docs/voxelStructureIO.md`。

## 1. 目标与范围

### v1（已完成）
1. 工程骨架：xmake 工程、LeviLamina Client SDK 本地包、vendored ImGui + DX11 钩子渲染管线。 ✅
2. 主窗口：快捷键开关（默认 M），ImGui 窗口含 地图 / 方块信息 / 实体 / 关于 页签。 ✅
3. 地图查看器：2D 俯视地图，逐区块读方块 + 调色板着色，渲染到 GPU 纹理；平移/缩放/点击拾取方块。 ✅
4. 方块信息面板：选中坐标的方块名、坐标、生物群系、方块实体 NBT 树形查看。 ✅
5. 实体查看器：附近实体列表（距离排序）+ 实体 NBT 只读查看。 ✅
6. 编辑（单人）：方块替换（setBlock）、方块实体 NBT 写回（SNBT→load）、实体传送/移除。 ✅
7. 数据源：客户端 BlockSource 缓存（已加载区块）。 ✅

### v2（后续）
- 单人全图地图：DBStorage 直读未加载区块（进程内 getDBStorage，键/调色板自实现解码）。
- 多人联机编辑：配套服务端模组 + ll::network 自定义包（EditSession 接口已预留）。
- 区块复制粘贴、pending ticks / HSA 可视化、.mcstructure 导入导出。
- 生物群系视图（Data3D 调色板渲染）。
- 进游戏实测与问题修复。

## 2. 架构

```
src/
  Mod.cpp            LL_REGISTER_MOD 入口，enable() 里挂渲染钩子 + 注册按键
  render/
    Dx11Hook.h/cpp   获取 ID3D11Device/DeviceContext/SwapChain（Present 钩子）
    ImGuiBackend.h/cpp  ImGui Win32+D3D11 backend 接线
  ui/
    EditorWindow.h/cpp  主窗口（页签、状态）
    MapView.h/cpp       地图画布：调色板着色、纹理上传、平移缩放、点击拾取
    BlockInspector.h/cpp 方块/NBT 信息面板
  world/
    Palette.h/cpp    1.18+ 子区块调色板解码（参照 BedrockLevelFormat，自实现）
    ChunkReader.h/cpp 数据源抽象：DbSource（DBStorage 直读）/ CacheSource（BlockSource）
    BlockColor.h/cpp 方块名→颜色表（自维护 JSON，运行时加载）
vendor/imgui          vendored ImGui（xmake 包或源码树）
```

关键规则：
- **只读解码自实现**：子区块/调色板/键格式逻辑按 bedrock-level 文档重写，不复制其代码。
- **写入只走引擎 API**：严禁直写 DBStorage key（内存缓存会覆盖、保存线程竞争会损坏）。
- **数据源抽象**：上层 UI 只依赖 ChunkReader 接口，SP/MP 两种实现互不影响。

## 3. 关键技术点

### 3.1 渲染接入（ImGui）
- 挂 LeviLamina 客户端 `AfterUIRenderEvent`/`BeforeUIRenderEvent` 或 DX11 Present 钩子拿设备上下文。
- 具体方案以 CoralMap 源码为参照：ImGui 需要 ID3D11Device + HWND；Windows 下取
  `FindWindowA("Minecraft", ...)`（Bedrock 窗口类名需实测）。
- ImGui 版本 1.91.x，backend 用 imgui_impl_win32 + imgui_impl_dx11。

### 3.2 数据读取
- `ll::service::getDBStorage()`：客户端进程中仅在本地世界可用；纯多人客户端返回空 → 回退 CacheSource。
- DBStorage 直读键格式（自实现解码）：
  - 区块键：`[x int32 LE][z int32 LE]([dim int32 LE])[type 1B]`，type 47=SubChunkTerrain(+y int8)。
  - SubChunk V9：`[ver 1B][层数 1B][Y int8]` + 每层 `[bits/type 1B][索引位打包][palette_len int32][NBT 条目...]`，
    索引序 XZY（4096 个，bits∈{0,1,2,3,4,5,6,8,16}），palette 条目 `{name,version,states}`。
  - 注意 1.26.x 的 LevelChunkFormat 实际版本号：DBStorage 侧 chunk 版本键值以游戏当前版本为准，
    首次实现时先按 1.18+ 布局解析，遇到新格式再适配。
- CacheSource：`player.getDimensionBlockSource().getBlock(pos)` 逐方块读（慢，仅已加载区块）。

### 3.3 方块颜色
- 自维护 `assets/block_color.json`：方块名→RGBA。首发内置常见方块色表（草、土、石、水、木、
  矿石等 ~100 项），运行时从模组资源目录加载，可扩展。

### 3.4 编辑（v2 预留接口）
- `EditSession` 抽象：SP 实现调内嵌服务端 `BlockSource::setBlock`；MP 实现发自定义包
  （ll::network::PacketBase），配套服务端模组执行。v1 只留接口不实现。

## 4. 构建与发布

- xmake + clang-cl（LLVM 23）+ VS Build Tools（MSVC 运行库 + Windows SDK）。
- 本地 SDK 包 `packages/levilamina-client-sdk.lua`：下载 LeviLamina Client 官方 release zip，
  用 dumpbin/lib 生成 LeviLamina 导入库，解出 ll/api 与 mc 头文件，依赖 bedrockdata client 包
  （做法参照 Lamium 的打包工程，实现为自写配方）。
- 仓库根 `lip.toml`（lip format 4，包 ID `github.com/Love1sAllYouNeed/BediEditor`——v1.5.0 起迁移；1.0.1–1.4.0 旧版本仍在旧 ID `github.com/damnminecraftxyzxyzxyz-ship-it/BediEditor` 下）：
  每个变体都有 `side="client"`、`platform="win-x64"` 条目（客户端模组，无服务端构建）。
  默认变体 `""`（= `26_60`）依赖 `"github.com/LiteLDev/LeviLamina" = ">=26.60.8 <26.61.0"`；
  变体 `26_51` 依赖 `"github.com/LiteLDev/LeviLamina#client" = "26.51.*"`。
  资产为各 Release 的 zip（`type="zip"`，`place = [{ src = "BediEditor/", dest = "mods/BediEditor/" }]`）；
  LeviMC 资源页据此收录并供 LeviLauncher 安装（收录条目加在 `LiteLDev/liteldev.github.io` 的 `content/mods/repos.txt`）。
- 仓库布局：**根目录布局 + git 分支**（`main` = 1.26.60；`mc-1.26.51` 分支 = 1.26.51；不再使用嵌套子目录，便于 LeviMC 官网索引）；
  两个分支根目录都放 `lip.toml`、`logo.png`、`CHANGELOG.md` 等仓库级文件，发布共用同一版本标签（两个 zip 在同一个 Release）。
- `manifest.json`：由 xmake 的 `modpacker` 按 `xmake.lua` 的 `modVersion` 生成（`type="native"`, `platform="client"`）。
- 开发期手动安装：`mods/BediEditor/{BediEditor.dll,manifest.json}`。

## 5. 里程碑

- M1 工具链就绪：git/xmake/LLVM/VS Build Tools 可用（进行中）
- M2 工程骨架 + ImGui 窗口跑通（编译通过）
- M3 地图查看器（已加载区块，CacheSource）
- M4 DBStorage 全图数据源（SP）
- M5 方块/NBT 只读检查器
- M6 打包脚本 + 安装说明
