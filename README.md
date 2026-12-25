# BediEditor

Minecraft Bedrock **LeviLamina Client** 游戏内世界编辑器（原生 C++20 模组 + ImGui 界面）。

功能对齐 BedrockMap：**地图**、**群系编辑**、**HSA（硬编码结构刷怪点）**、**区块复制 / 粘贴**、
**结构导出 / 导入（.mcstructure）**、**方块实体 / 实体 / 玩家 NBT 编辑**，以及**界面设置 / 主题美化**
（深色·浅色、主题色、字体大小、背景不透明度、界面动画、顶部导航栏样式、页面描述/提示框、群系列表高度；保存到 `ui.json`）。

> 本项目是非官方社区模组，与 Mojang / Microsoft / LiteLDev 无关。修改世界数据前请先备份存档。
>
> 仓库：<https://github.com/Love1sAllYouNeed/BediEditor> ・发布包与更新记录见 [Releases](https://github.com/Love1sAllYouNeed/BediEditor/releases) 与 [CHANGELOG.md](CHANGELOG.md)。
>
> 注（2026-12-25）：账号已改名为 `Love1sAllYouNeed`；本历史版本已统一归档到新包 ID `github.com/Love1sAllYouNeed/BediEditor`（版本列表 1.0.1–1.5.1，旧 ID 页不再保留），以上链接已更新为新地址。

## 版本与目录

仓库同时包含两个 Minecraft 版本的工程（功能一致，源码只差 2 个文件：客户端钩子入口与 `BlockType::mMaterial` 兼容）：

| 目录 | Minecraft | LeviLamina Client | 发布包（Releases） |
|---|---|---|---|
| [`BediEditor/`](BediEditor/) | 1.26.60.x | 26.60.x | `BediEditor-v1.3.1-mc1.26.60-ll26.60.x.zip` |
| [`26.51/`](26.51/) | 1.26.51.x | 26.51.9 | `BediEditor-v1.3.1-mc1.26.51-ll26.51.9.zip` |

- 安装：下载对应版本的发布包，解压到 `<LeviLauncher 实例>/mods/`（得到 `mods/BediEditor/BediEditor.dll` + `manifest.json`），
  启动游戏进入单人世界，按 **M** 打开 / 关闭编辑器。
- 26.51 兼容细节、离线数据格式核对与实机验证清单见 [`26.51/docs/PORTING-26.51.md`](26.51/docs/PORTING-26.51.md)。

## 功能一览

- **地图**：2D 俯视地表图，自动扫描玩家周围已加载区块（半径 12 区块）；地表色 = 方块顶面**贴图平均色 × 群系染色**
  + 高度阴影（树影）；玻璃 / 屏障 / 结构空位 / 传送门等透视方块会看到下层；网格 / 坐标 / 群系着色开关；
  **左键拖动平移、滚轮缩放**；**右键点选方块、右键双击选整区块、右键拖动框选（PS 风格：新建 / 加选 / 减选，Shift 加选、Alt 减选）、
  Ctrl+右键多点选**；方块变化实时刷新；悬停显示坐标 / 群系 / 方块名。
- **群系**：地图选中列读取群系；选目标群系后把选区覆盖列的整列群系改为目标群系
  （已加载区块走 `LevelChunk::_setBiome` + 存盘；未加载区块直接改写 LevelDB 的 Data3D/Data2D 群系数据），
  可勾选「同时修改未加载区块」。写后需退出重进（或重载区块）生效，编辑器顶部有提示。
- **HSA（结构刷怪点）**：读取 / 扫描 / 单点新增（地图右键选点）/ Ctrl+右键多点批量 / 整区块批量 / 区块复制粘贴含 HSA；
  只写 LevelDB 区块键 57（与 BedrockMap 格式一致），写后需退出重进生效。
- **区块**：地图选区块 → 复制 / 粘贴（方块、方块实体、HSA）。
- **结构**：选区（X/Z + Y 范围）导出 / 导入 `.mcstructure`（方块调色板与状态、方块实体、实体）。
- **方块信息 / 实体 / 玩家**：NBT 树形编辑（搜索、十六进制、行内编辑、右键多选菜单、片段、SNBT 文本、`Ctrl+Z` 撤销 / `Ctrl+Y` 重做 / `Ctrl+C` 复制 / `Ctrl+X` 剪切 / `Ctrl+V` 粘贴 / `Delete` 删除；粘贴到 List 追加元素、粘贴到 Compound 按同名 key 覆盖；行内输入框宽度按字号/数值自适应，数值步进为自绘 -/+ 按钮不挤占输入框）；
  每个 NBT 编辑界面顶部提示「建议在每次编辑前重新读取一次」。
- **设置 / 主题美化**：「设置」页可调 **深色 / 浅色模式**（切换约 0.25s 平滑渐变）、**主题颜色**（8 个预设 + 自定义取色，切换同样渐变）、
  **字体大小**（14–24 px，松手后重建微软雅黑字体图集）、**背景不透明度**（30%–100%）、**顶部导航栏样式**（胶囊导航 / 经典页签）、
  **页面描述模式**（保留文字描述 / 精简为悬停提示，默认精简）、**提示框背景不透明度**（仅影响悬停提示，不影响菜单/弹窗）、
  **群系列表高度**（80–600 px）、**界面动画总开关 + 逐项开关**（主题渐变、页面/窗口淡入、导航胶囊滑动、地图平滑缩放/跟随、
  选框流动虚线、「已修改」闪烁、NBT 树平滑滚动）；即时生效并自动保存到 `mods/BediEditor/ui.json`。
  顶部导航栏（胶囊导航：圆角轨道 + 主题色滑动胶囊；经典页签：原 TabBar 风格）支持**点击**或**按住鼠标左右拖动**切换页面；
  群系列表可在「群系」页拖动列表下方分隔条调整高度（双击恢复 180 px）；NBT 树形编辑滚轮带平滑缓动；
  全局圆角、主题色标题栏/页签/按钮/输入框/滑块/滚动条、深/浅色自适应的提示/错误/成功文字，NBT 选中行随主题色。
- **输入法**：编辑器打开时临时关闭 IME，避免中文输入法吞键。

## 注意

- 写操作（群系、HSA、区块复制粘贴、结构、NBT 等）**仅支持单人世界**；联机只读。
- 群系 / HSA 写入后按提示**退出重进**验证；NBT 修改建议每次编辑前先「重新读取」。
- 仅供学习与单机使用；在服务器使用请遵守服务器规则。

## 构建

环境：Windows x64、VS 2022 Build Tools（C++）、LLVM/clang-cl、xmake ≥ 3.1.3、Git。
在对应版本目录下：

```powershell
xmake f -a x64 -m release -p windows --target_type=client -y
xmake
```

产物在 `dist/mods/BediEditor/`。详见 [`BediEditor/docs/BUILD.md`](BediEditor/docs/BUILD.md)（`26.51/` 下同样有一份）。
各版本依赖与本地 `xmake-repo` 说明见该文档。

## 文档

- [`BediEditor/docs/INSTALL.md`](BediEditor/docs/INSTALL.md) — 安装与功能/操作详解
- [`BediEditor/docs/DESIGN.md`](BediEditor/docs/DESIGN.md) — 实现、线程模型、数据格式
- [`BediEditor/docs/BUILD.md`](BediEditor/docs/BUILD.md) — 构建指南
- [`BediEditor/docs/PROVENANCE.md`](BediEditor/docs/PROVENANCE.md) — 来源与许可（含参考项目与依赖许可）
- [`26.51/docs/PORTING-26.51.md`](26.51/docs/PORTING-26.51.md) — 1.26.51 兼容说明
- [`CHANGELOG.md`](CHANGELOG.md) — 更新记录

## 许可与致谢

本项目以 **MIT** 许可开源（见 [`LICENSE`](LICENSE)）。

- 思路/格式参考（未复制代码）：BedrockMap（AGPL-3.0）、bedrock-level（AGPL-3.0）；
  CoralMap（CC0-1.0）的 DX11 Present + ImGui 接入验证；Lamium（LGPL-3.0-only）的客户端 SDK 打包与贴图取色做法。
- 依赖：LeviLamina / LeviBuildScript（LGPL-3.0）、imgui（MIT）、nlohmann_json（MIT）、stb（MIT/Public Domain）、
  LiteLDev/xmake-repo 的包配方（各包遵循其自身许可）等。
- 详见 [`BediEditor/docs/PROVENANCE.md`](BediEditor/docs/PROVENANCE.md) 与编辑器内「关于」页。
