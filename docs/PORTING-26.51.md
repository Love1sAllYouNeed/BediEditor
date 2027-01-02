# BediEditor × Minecraft 1.26.51（LeviLamina 26.51.9）兼容说明

`mc-1.26.51` 分支（本分支，根目录布局）是 BediEditor 面向 **Minecraft Bedrock 1.26.51.x / LeviLamina Client 26.51.9** 的兼容分支。
功能与 `main` 分支（26.60 主线）保持一致；源码只差 2 个文件（见下），其余完全共用。

## 构建

```powershell
# 在仓库根目录（mc-1.26.51 分支）
xmake f -a x64 -m release -p windows --target_type=client -y
xmake -r
# 产物：dist/mods/BediEditor/BediEditor.dll + manifest.json（bin/BediEditor/ 为 modpacker 输出）
# 或：scripts/build.ps1 -Release
```

依赖（本目录 `xmake-repo/` 已配好）：

| 包 | 版本 | 说明 |
|---|---|---|
| `levilamina-client-sdk` | **26.51.9** | 头文件取自 LeviLamina `v26.51.9` 源码 zip（sha256 `fc1b9a30…`）；运行时取自 `levilamina-v26.51.9-client-release-windows-x64.zip`（sha256 `0239fcc4…`），用 dumpbin 导出表生成 `LeviLamina.lib` |
| `bedrockdata` | **v26.51.1-client.12** | LL 26.51.9 的 `xmake.lua` 指定版本（sha256 `67367c0f…`）；prelink 用于把游戏符号解析成 `bedrock_runtime_api.lib` |
| `prelink` | **v0.8.7** | 配方里 `v26.51.1-client.12 → prelink v0.8.7` |
| `stb` | 2025.03.14 | 贴图解码（stb_image） |
| `levibuildscript` / `imgui` / `nlohmann_json` | 同主线 | |

## v1.9.4 同步说明（2027-01-02 晚）

- 26.51 分支与主线同步 v1.9.4 全部改动：`NameSuggest` / `EnchantSuggest` 在浮层打开时预认领 ↑↓/Tab/滚轮键（长按连续切换不退出编辑；滚轮滚列表）；两套候选列表加平滑滚动动画；`InventoryEditor` 弹窗打开淡入 / 关闭淡出；版本与关于页同步。26.51 专属 `PlayerHook.h` / `MapView.cpp` 未改。
- 构建：26.51 DLL SHA-256 `4C0F31AD021EA2EE223A4C60E58183873610B882F80E607BB2121D85689BB0A7`（4,279,296 B）；仅构建验证（未实机）。

## v1.9.3 同步说明（2027-01-02 晚）

- 26.51 分支与主线同步 v1.9.3 全部改动：方块实体 SNBT 自动换行；搜索改拼音首字母/全拼+重定向；1.26.60 方块 ID 表 1507 条 + 36 旧别名；草/树叶等群系染色与草侧 overlay 叠加、平面植物图标；tag 分隔条移到底部；提示收纳；写入/重新读取按钮主题色；魔咒 id 列表（`EnchantIds.inc` + `EnchantSuggest`）。
- 新增源文件：`src/ui/BlockAliases.inc`、`NameSearch.inc`、`EnchantIds.inc`、`EnchantSuggest.h/.cpp`；`GameIdTables.inc` 方块表重写。26.51 专属 `PlayerHook.h` / `MapView.cpp` 未改；仅构建验证（未实机）。
- 构建：26.51 DLL SHA-256 `63C74BA6DB7214979C49D4D092A744E989153B13ABA6108B68DCB7D614E60409`（4,274,176 B）。

## v1.9.2 同步说明（2027-01-02）

- 26.51 分支与主线同步 v1.9.2 全部改动（实体页 O(1) 性能修复 / SNBT 自动换行 / tag 区高度可拖拽 + 弹窗随字号缩放 / 空槽位与已用格数 / ench 追加附魔条目 / 3D 方块与缺失物品 Wiki 渲染图 69 张 / 等轴测 52×60）；渲染图位于 `assets/renders/`，头像位于 `assets/entities/heads/`（88 PNG）。
- 26.51 **仅构建验证**（同源，仍只差 `PlayerHook.h` 与 `MapView.cpp` 2 个文件），未做 26.51 实机；26.60 实机见 CHANGELOG / release notes。

## 与 26.60 分支的差异（只改了 2 个源文件）

### 1. `src/helper/PlayerHook.h` —— 客户端每帧钩子

- **26.60**：`LL_TYPE_INSTANCE_HOOK(..., ClientInstance, &ClientInstance::$update, bool, bool isInitFinished, bool allowGameUpdate)`。
- **1.26.51 / LL 26.51.9**：
  - `ClientInstance::update` 只有 1 个参数（`bool isInitFinished`），且 **`ClientInstance::$update` / `$frameUpdate` / `$updateScreens` 在 26.51 的符号数据里解析不到**
    （链接会报 LNK2019；用探针验证过：`MinecraftGame::$update` 能解析，`ClientInstance::$update/$frameUpdate/$updateScreens` 均不能）。
  - 因此改钩 **`MinecraftGame::$update`（void）**，在 `origin()` 之后用 `ll::service::getClientInstance()` 取 `ClientInstance`——
    与 Lamium 0.4.0（26.51 版）的做法一致。
- 每帧逻辑抽成公共函数 `handleClientTick(ClientInstance* ci)`（IME 同步、进/退世界、维度切换、方块变化监听、玩家位置、地图扫描、客户端快照、鼠标抓取），
  26.60 分支调用 `handleClientTick(this)`，26.51 分支调用 `handleClientTick(clientOpt.as_ptr())`（`getClientInstance()` 为空时按“不在世界”处理，可正常触发离开世界清理）。
- 版本判别宏：`BEDI_VERSION_26_51`（由 SDK 包的 `on_load` 在 26.51.9 时加 `add_defines`）。

### 2. `src/ui/MapView.cpp` —— `BlockType::mMaterial` 形态

- **26.60**：`BlockType::mMaterial` 是 `TypedStorage<1,2,Material>` 包装，可用 `mMaterial->mType`。
- **1.26.51**：`BlockType::mMaterial` 是 `Material` 对象本身，需 `mMaterial.mType`。
- 用模板辅助函数 `blockMaterialType(bt)`（`if constexpr (requires { bt.mMaterial->mType; })`）同时兼容两版；用于地图扫描跳过玻璃/屏障/结构空位/传送门（透视方块）。

### 3. 其他（非源码）

- `manifest.json` 模板去掉了 `clientSide` 字段（26.51 的模组清单是 `{name, entry, version, type:"native", platform:"client"}`，与实例里 Lamium 0.4.0 / LeviOptimize 一致）。
- 仓库根 `lip.toml` 的 `26_51` 变体：依赖 `github.com/LiteLDev/LeviLamina#client = "26.51.*"`（26.51 的 LL 发布仍是 tooth.json 包，客户端构建在 `client` 变体；资源包为 Release 的 `BediEditor-v1.4.0-mc1.26.51-ll26.51.9.zip`，安装到 `mods/BediEditor/`）。
- `xmake.lua`：`add_requires("levilamina-client-sdk 26.51.9")`，并新增 `stb 2025.03.14`。
- 本目录 `xmake-repo/`：`levilamina-client-sdk` 配方新增 26.51.9 版本（源码/运行时 URL + sha256 + `bedrockdata v26.51.1-client.12`）；`bedrockdata/versions.txt` 新增 `v26.51.1-client.12`。

## 1.26.51 数据格式核对（离线 LevelDB SSTable 解析抽查）

抽查 1.26.51 的 5 个世界存档：

- 区块键类型：`43`(Data3D) / `44` / `47` / `49` / `51` / `53` / `54` / `63` / `64` / `65` / `119` 等，与 1.26.60 相同；
- **没有 `45`(Data2D)**（1.26.60 世界同样没有）→ 群系只走 `Data3D (43)`；本模组「未加载区块改群系」走 43 分支（45 仅作为旧格式兜底）；
- **没有 `57`(HSA)**（未编辑过的世界本来就没有；1.21.10+ 游戏不再保存 HSA）；
- `Data3D` 载荷结构与 26.60 一致：512 字节高度图 + 16³ 子区块（头 `(bits<<1)|1` 位压缩调色板 / `1`+i32 单色 / `0xFF` 空），
  抽到的 1.26.51 区块用本模组同一套编解码可正常解析 → **原始群系读写与 HSA 写入（57 号键）逻辑无需改动**。

> 注意：HSA 的「只写 DB 键 57、游戏仍读取它做结构刷怪」是在 1.26.60 上实测确认的行为；1.26.51 按同一世代逻辑推断相同，**需在 1.26.51 实例里实测确认**（见下）。

## 1.26.51 实机验证清单

把 `dist/mods/BediEditor/` 部署到 1.26.51（LeviLamina 26.51.9）实例的 `mods/` 下，启动游戏后建议按顺序确认：

1. 能进游戏、模组加载（`mods/BediEditor/logs/bedieditor.log` 出现 `BediEditor load()/enable()`、`ClientInstanceUpdateHook: first call (MinecraftGame::update)`）；
2. 按 M 打开编辑器；「地图」页出现地形（贴图平均色×群系染色）、悬停信息、左键拖动平移、右键点选/双击选整区块/右键框选/加选/减选；
3. 群系修改：已加载区块 `_setBiome` + `saveLiveChunk`；未加载区块走 `Biome raw edit`（Data3D）；退出重进后生效；
4. 区块复制/粘贴、结构导出/导入、实体/玩家/方块 NBT 编辑；
5. HSA：单点/多点/整区块批量加 → 重进游戏（或重载区块）后用 `/summon` 或等待女巫塔刷怪验证（同 26.60 的验证方式）；读取 HSA 应能读到DB 里的记录。
6. 如有异常：把 `mods/BediEditor/logs/bedieditor.log` 与崩溃 trace 发回。

## v1.9.2 同步记录（2027-01-02）

- 26.51 分支已同步 v1.9.2 全部新功能与文件：`GameAssets.*`、`GameIdTables.inc`、`EntityImages.inc`、`ItemIconAliases.inc`、`InventoryEditor.*`、`NameSuggest.*`、`UiLayout.h`、`SmoothScroll.h`、`assets/entities/`（135 PNG + ATTRIBUTION/COVERAGE），以及 NbtTreeView / EditorWindow / EntityInspector / BlockInspector / PlayerPanel / SettingsPanel / BiomePanel / ChunkPanel / StructurePanel / UiTheme / DX11Hook / InputHandler / BediEditor 的全部改动。
- 26.51 仍保留上述 2 个专属文件差异：`src/helper/PlayerHook.h`（`MinecraftGame::$update` + `BEDI_VERSION_26_51`）与 `src/ui/MapView.cpp`（`blockMaterialType()` 兼容 `mMaterial` 对象；新 MapView 的 `animMap()` 由本分支 `UiTheme` 支持，构建通过）。其余源文件与 `main` 完全一致。
- 构建：`xmake` 通过；产物 `dist/mods/BediEditor/`（DLL 3,650,048 B，SHA-256 `A3EB6B8CA19F87B16F08DDFB75F9C83A7BAB578C8579580788B5F4C5A5CBF237`；`manifest.json` version 1.9.0；`assets/entities/` 135 PNG）。发布包 `BediEditor-v1.9.2-mc1.26.51-ll26.51.9.zip` 含 `assets/entities/`。
- **未实机**：本版 26.51 仅完成构建验证（与 26.60 同源）；如需实机，请先备份世界，并按上方清单逐项确认，重点看：物品栏/末影箱弹窗（游戏内物品图标）、ID 自动补全、实体/方块外观图与中文名、关闭淡出、设置页光标大小、窄窗换行、平滑滚动。
- 注意：安装时必须保留 `mods/BediEditor/assets/entities/`，否则实体/玩家外观图不显示（其余功能可用）。

## 后续维护

- 新功能请改 `main` 分支（26.60 主线）并同步到本分支（`mc-1.26.51`）；两边只有上述 2 个文件需要保留 `#ifdef BEDI_VERSION_26_51` 分支（当前写法对两版都兼容，可直接合并回主线）。
- 若未来 LL 26.51.x 更新导致钩子符号变化：优先用 `ll::memory::SymbolView`/探针确认可解析的 `$` 符号，或改钩 `MinecraftGame::$update` 一类始终存在的入口。
