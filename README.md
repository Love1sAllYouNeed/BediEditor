<p align="center"><img src="logo.png" width="128" alt="BediEditor logo"></p>

# BediEditor

Minecraft Bedrock **LeviLamina Client** 游戏内世界编辑器（原生 C++20 模组 + ImGui 界面）。

功能对齐 BedrockMap：**地图**、**群系编辑**、**HSA（硬编码结构刷怪点）**、**区块复制 / 粘贴**、
**结构导出 / 导入（.mcstructure）**、**方块实体 / 实体 / 玩家 NBT 编辑**，以及**界面设置 / 主题美化**
（深色·浅色、主题色、字体大小、背景不透明度、界面动画、顶部导航栏样式、页面描述/提示框、群系列表高度、HSA 列表高度、编辑器快捷键；保存到 `ui.json`）。

> 本项目是非官方社区模组，与 Mojang / Microsoft / LiteLDev 无关。修改世界数据前请先备份存档。
>
> 仓库账号已由 `damnminecraftxyzxyzxyz-ship-it` 改名为 `Love1sAllYouNeed`（GitHub 旧链接自动重定向）。**自 v1.5.0 起 lip 包 ID 与资源页地址迁移到新用户名** `github.com/Love1sAllYouNeed/BediEditor`；**1.0.1–1.4.0 历史版本也已于 2026-12-25 统一归档到新 ID 下（资源页版本列表 1.0.1–1.5.1 与 1.5.3（v1.5.2 已撤回））；旧 ID 页不再保留（旧地址链接失效）**。之前用旧 ID 安装的用户请安装新 ID 的 v1.5.0+。
>
> 仓库：<https://github.com/Love1sAllYouNeed/BediEditor> ・发布包与更新记录见 [Releases](https://github.com/Love1sAllYouNeed/BediEditor/releases) 与 [CHANGELOG.md](CHANGELOG.md)。
>
> 资源页 / LeviLauncher：<https://levimc.org/zh-Hans/mods/github.com/Love1sAllYouNeed/BediEditor/> ・以 [lip.toml](lip.toml) 发布（LeviMC 已收录，见[下方](#levimc--levilauncher-模组页面)）。

- **下界（dim=1）地图 / HSA / 多窗口**：下界地图与整区块 HSA 改为**以玩家当前高度为准**：从玩家所在层向下找可见方块（站/飞到哪层就显示/修改哪层，不再被屋顶基岩/天花板挡住）；下界默认类型为「1 下界要塞」（2 沼泽小屋 / 3 海底神殿 / 5 掠夺者前哨站仅主世界结构，选错会红字提示）；多选框时 HSA 的「当前区块」/读取/整区块批量按最近一次加选框定位（不再用包围框中心）；长结果状态文字自动换行（不再被窗口右边缘截断）；独立窗口中的下拉菜单弹层始终在最前、可正常点选。

## 分支与版本

仓库采用**根目录布局 + git 分支**管理两个 Minecraft 版本（不再用嵌套子目录，方便 LeviMC 官网索引）：

| 分支 | lip 变体 | Minecraft | LeviLamina Client | 发布包（Releases） |
|---|---|---|---|---|
| `main`（本分支） | `""`（默认）、`26_60` | 1.26.60.x | 26.60.x（≥26.60.8） | `BediEditor-v1.8.0-mc1.26.60-ll26.60.x.zip` |
| [`mc-1.26.51`](https://github.com/Love1sAllYouNeed/BediEditor/tree/mc-1.26.51) | `26_51` | 1.26.51.x | 26.51.9 | `BediEditor-v1.5.3-mc1.26.51-ll26.51.9.zip` |

- 两个分支的源码只差 2 个文件（客户端钩子入口、`BlockType::mMaterial` 兼容）；工程、构建命令与文档结构完全相同。
- 两个构建共用同一个版本标签（如 `v1.8.0`，两个 zip 在同一个 Release 中）；26.51 的差异说明、离线数据核对与实机验证清单见 [`mc-1.26.51` 分支的 `docs/PORTING-26.51.md`](https://github.com/Love1sAllYouNeed/BediEditor/blob/mc-1.26.51/docs/PORTING-26.51.md)。

## 安装

**方式一：LeviLauncher → 资源中心 → LeviMC（推荐，自动更新）**

在 LeviLauncher 的「资源中心」卡片打开 **LeviMC**，搜索 `BediEditor`（或直接打开上面的资源页），点安装并选择实例。
默认安装 1.26.60 构建；**1.26.51 实例请在模组页面把变体切换到 `26_51`**（或使用 `levimc://install/github.com/Love1sAllYouNeed/BediEditor?variant=26_51&side=client`）。

**方式二：lip 包管理器**

```powershell
lip install github.com/Love1sAllYouNeed/BediEditor            # 默认变体：1.26.60 / LL 26.60.x
lip install github.com/Love1sAllYouNeed/BediEditor#26_51      # 变体 26_51：1.26.51 / LL 26.51.9
# 历史版本（1.0.1–1.4.0）同样用新 ID 安装（旧包 ID 已随旧 ID 页下线）：lip install github.com/Love1sAllYouNeed/BediEditor@1.4.0
```

**方式三：手动安装**

下载对应分支/版本的发布包，解压到 `<LeviLauncher 实例>/mods/`（得到 `mods/BediEditor/BediEditor.dll` + `manifest.json`），
启动游戏进入单人世界，按 **M** 打开 / 关闭编辑器。

## LeviMC / LeviLauncher 模组页面

仓库根部提供 [lip.toml](lip.toml)（lip format 4，包 ID **`github.com/Love1sAllYouNeed/BediEditor`**——v1.5.0 起迁移到新用户名；1.0.1–1.4.0 历史版本已于 2026-12-25 统一归档到该 ID 下（旧 ID 页不再保留）；两个分支内容相同），
供 [levimc.org 资源](https://levimc.org/zh-Hans/mods/) 与 LeviLauncher 的 LeviMC 页面读取：

- 每个变体都有 `side = "client"`、`platform = "win-x64"` 条目（LeviLauncher 只列出/安装含 Windows x64 客户端构建的模组）；
- 变体：`""`（默认）与 `26_60` = 1.26.60 / LL `>=26.60.8 <26.61.0`；`26_51` = 1.26.51 / LL `26.51.*`（依赖 `LeviLamina#client`）；
- 资产为各 Release 里的同名 zip（`type = "zip"`，`place` 到 `mods/BediEditor/`）；`[info] tags = ["utility", "management"]`，图标 `logo.png`；
- 收录：已通过 PR #179 收录；PR #180 把 [`repos.txt`](https://github.com/LiteLDev/liteldev.github.io/blob/main/content/mods/repos.txt) 行更新为 `Love1sAllYouNeed/BediEditor`。
  **包 ID 迁移与历史版本归档已生效（2026-12-25，无需再提 PR）**：新 ID（`github.com/Love1sAllYouNeed/BediEditor`）是唯一正式条目，**1.0.1–1.8.0 中除已撤回的 v1.5.2 外统一列在新页**（v1.5.3 有已知问题，建议用 v1.8.0）（1.0.1–1.4.0 旧标签已改到新 ID 并重新打 tag）；旧 ID 页不再保留（旧地址链接失效）。Launcher 搜索/资源页显示新 ID 的完整版本列表。

## 功能一览

- **地图**：2D 俯视地表图，自动扫描玩家周围已加载区块（半径 12 区块）；地表色 = 方块顶面**贴图平均色 × 群系染色**
  + 高度阴影（树影）；玻璃 / 屏障 / 结构空位 / 传送门等透视方块会看到下层；网格 / 坐标 / 群系着色开关；
  **左键拖动平移、滚轮缩放**；**右键点选方块、右键双击选整区块、右键拖动框选（PS 风格：新建 / 加选 / 减选，Shift 加选、Alt 减选）、
  Ctrl+右键单击多点选 / Ctrl+右键拖动连续多选方块（橙色点，不再加选框）**；**Ctrl+Shift 或 Ctrl+Alt + 右键按住选区拖动 = 整体平移选区**
  （不改变形状；悬停/拖动时选区边框平滑加粗发光并带动画，拖动中显示 Δx/Δz；未按在选区上时 Ctrl+Shift / Ctrl+Alt 仍为加选框 / 减选框）；
  需要加选框时用：加选模式 / Shift+右键拖动，或 Ctrl+Shift+右键拖动（未按在选区上）；Ctrl+Alt+右键拖动（未按在选区上）= 减选框；
  选区由矩形加 / 减按顺序合成，可拼出任意直角多边形 / 带洞区域，
  选中区域高亮并沿真实轮廓画流动虚线，减选实时挖掉区域；方块变化实时刷新；悬停显示坐标 / 群系 / 方块名。
  地图工具栏有「清除选区」与**「清除多选（N）」**（一键清除全部橙色多选方块；区块页 HSA 区也有「清除多选」）。
  地图工具栏还有**「加载范围」开关**（默认开）：用绿色边界 + 淡绿高亮标出**玩家可加载 / 可编辑的区块**（服务端已加载，以玩家为中心；范围随玩家位置与渲染/模拟距离设置变化，参考 MCWiki——模拟距离主要控制 tick，渲染距离控制可见/加载范围；以服务端实际已加载为准），范围外压暗、无法修改群系；不采用内存强制加载/覆写。
  悬停信息条显示中文群系名 + 英文 ID（参照 MCWiki 基岩版群系 ID 表）。
  **选区光标**：普通选区=十字准星；加选区=右下带 + 的十字；减选区=右下带 − 的十字；移动选区=指针+右下虚线选框（矢量绘制+白色描边；拖动时放大并主题色高亮）。
  设置 →「地图操作」可开关**左右键功能互换（仅地图内）**：开启后左键 = 选取/框选/移动选区，右键拖动 = 平移地图。
- **群系**：地图选中列读取群系；群系列表带**中文译名**（参照 [MCWiki「生物群系/ID/基岩版」](https://zh.minecraft.wiki/w/%E7%94%9F%E7%89%A9%E7%BE%A4%E7%B3%BB/ID/%E5%9F%BA%E5%B2%A9%E7%89%88)，显示为「中文名 + 英文 ID」），可按中文名 / 英文名 / id 搜索；选目标群系后把选区覆盖列的整列群系改为目标群系。
  - 只有**服务端已加载区块**（地图「加载范围」绿色范围内）能修改；范围随玩家位置与加载设置变化（参考 MCWiki：模拟距离主要控制 tick，渲染距离控制可见/加载；以服务端实际已加载为准）。范围外 / 未加载区块不会生效，也不做内存强制加载/覆写。
  - 已加载区块：`LevelChunk::_setBiome` 改内存 + 直接写回 LevelDB 的 Data3D/Data2D 并回读校验（`saveLiveChunk` 实测不落盘群系，已修复）；DB 里还没有 Data3D 的新生成区块用内存 `serializeBiomes()` 现场生成 Data3D 写入，不再依赖游戏退出保存；空子区块 0xFF 统一归一化为原群系（避免加载器拒绝整块 Data3D），写入后做「表层 + 顶层」校验与 6 次延迟复核防止并发保存覆盖；新生成 / 尚未被游戏保存的区块（无版本键 44）会先让游戏完整存盘（saveLiveChunk：方块 + Data3D + 44，并校验落盘）再改写 43——不能只补写 44（v1.5.3 问题：重进会变空区块、方块消失；v1.5.6 修复）；存盘失败或未加载则安全跳过。
  - 未加载区块：默认不勾选「同时修改未加载区块」（未加载区块直接跳过）；仅当 DB 里已有该区块群系数据（以前加载/保存过）时，勾选后才尝试 raw 改写；未保存过数据的新区域不会生效（结果中会提示）。
  - 写后需退出重进（或重载区块）生效，编辑器顶部有提示。
- **HSA（结构刷怪点）**：读取 / 扫描 / 单点新增（地图右键选点）/ Ctrl+右键多点批量 / 整区块批量 / 区块复制粘贴含 HSA；
  只写 LevelDB 区块键 57（与 BedrockMap 格式一致），写后需退出重进生效。
  **快捷添加（给选中区域同一种方块上方加 HSA）**：选区每列取与地图同层的可见顶面方块（主世界=高度图地表；下界=从玩家所在层向下第一个可见方块）；顶面方块 Name == 目标方块时，在其上方 Y偏移 格加刷新点。目标方块可改（输入方块 Name，如 `minecraft:gold_block` 金块），「恢复默认方块」按类型还原：下界要塞=下界砖块(`minecraft:nether_brick`)、女巫小屋=云杉木板(`minecraft:spruce_planks`)、海底神殿=海晶石(`minecraft:prismarine`)、掠夺者前哨站=白桦木板(`minecraft:birch_planks`)；切换新增类型自动带出默认。只改匹配到目标方块的区块（未匹配区块原有 HSA 不动）；按「重复添加 HSA」替换/原地追加；单次最多 4096 个匹配列；添加后列表自动刷新。
  **重复盒子分组**：同一位置的多个盒子在 DB 中连续排列（按位置排序），读取列表与 CoralFans `/hsa list`（按盒子顺序输出、聊天栏只显示末尾若干条）都能连续看到同一位置的多个叠加项；「保存 HSA」也会按位置分组。
  **「重复添加 HSA」复选框**（默认不勾选）：不勾选=先替换（清空）目标区块原有 HSA 再添加本次 HSA；勾选=保留原有 HSA、直接原地追加（允许完全相同/重复的盒子叠加，HSA 可原地叠加；读取列表与 CoralFans 等工具中可见多个）。对单点 / 多选批量 / 整区块批量添加均生效，区块粘贴仍按原规则替换。
  **读取列表**：读取到的 HSA 显示在可滚动列表中（像群系列表；拖动列表下方分隔条调整高度 80–600 px，默认 200 px；设置页 → 布局 → HSA 列表高度同步），重复叠加的条目逐个列出并在标题/读取结果显示重复数量；「扫描附近 HSA」结果同样可滚动；单点/批量/多选添加后列表自动刷新。
- **区块**：地图选区块 → 复制 / 粘贴（方块、方块实体、HSA）。
- **结构**：选区（X/Z + Y 范围）导出 / 导入 `.mcstructure`（方块调色板与状态、方块实体、实体）。
- **方块信息 / 实体 / 玩家**：NBT 树形编辑（搜索、十六进制、行内编辑、右键多选菜单、片段、SNBT 文本、`Ctrl+Z` 撤销 / `Ctrl+Y` 重做 / `Ctrl+C` 复制 / `Ctrl+X` 剪切 / `Ctrl+V` 粘贴 / `Delete` 删除；粘贴到 List 追加元素、粘贴到 Compound 按同名 key 覆盖；行内输入框宽度按字号/数值自适应，数值步进为自绘 -/+ 按钮不挤占输入框）；
  每个 NBT 编辑界面顶部提示「建议在每次编辑前重新读取一次」。**数值编辑**：鼠标悬停或选中数字输入框时滚轮直接加减（Shift 加速：整数 ±10、浮点 ±1、十六进制 ±0x10）；行内 `-`/`+` 支持长按连续加减、越按越快（0.35s 后连发，间隔 0.11s→0.025s，步长 1→2→3→5→10；一次长按只记一步撤销）。**标签旁显示中文注解**（参考 Minecraft Wiki《基岩版存档格式》的实体 / 方块实体 / 物品格式：Pos 坐标、Motion 速度、Inventory 物品栏、abilities 玩家能力、ActiveEffects 状态效果、Attributes 属性等），悬停注解看详细说明；工具栏「中文注解」可开关。
- **设置 / 主题美化**：「设置」页可调 **深色 / 浅色模式**（切换约 0.25s 平滑渐变）、**主题颜色**（8 个预设 + 自定义取色，切换同样渐变）、
  **字体大小**（14–24 px，松手后重建微软雅黑字体图集）、**背景不透明度**（30%–100%）、**顶部导航栏样式**（胶囊导航 / 经典页签）、
  **地图左右键互换（仅地图内）**、**页面描述模式**（保留文字描述 / 精简为悬停提示，默认精简）、**提示框背景不透明度**（仅影响悬停提示，不影响菜单/弹窗）、
  **群系列表高度 / HSA 列表高度**（80–600 px）、**界面动画总开关 + 逐项开关**（主题渐变、页面/窗口淡入与分离·合并、导航胶囊/页签滑动、地图平滑缩放/跟随、
  选框流动虚线、「已修改」闪烁、NBT 树平滑滚动）；即时生效并自动保存到 `mods/BediEditor/ui.json`。
  **顶部导航栏**：胶囊导航（圆角轨道 + 主题色滑动胶囊）——点击或按住左右拖动切换页面；**按住某项时该项轻微放大**（约 +10% 宽、上下 +2.4px，带平滑动画）；
  **经典页签**（原 TabBar 风格）为浏览器式操作：**拖动主窗口时页签随窗口整体平移，不再左右晃动/回弹**；`点击`切换页面；**按住页签左右拖动调整顺序**（其他页签滑动让位、插入处主题色指示条；同位置放下不会丢页签）；
  **把页签拖到主窗口外松开 → 该页在新窗口打开**（淡入放大）；**把新窗口的页签或标题栏拖回主窗口 → 合并**（页签栏内按落点插入、内容区恢复原位置；
  点独立窗口 X 或「合并回主窗口」也会合并，窗口收进页签的动画）；独立窗口始终显示在主窗口之上（不会被主窗口盖住找不到）；
  拖动中半透明幽灵页签跟随光标并提示「新建窗口 / 合并回主窗口」；切到胶囊导航时自动合并所有独立窗口；
  **「设置 → 顶部导航栏 → 重置导航栏布局」**：恢复原始顺序（地图 方块信息 实体 玩家 结构 区块 群系 设置 关于）、合并所有独立窗口、回到地图页并清除已保存布局。
  经典页签顺序、独立窗口位置/大小与**主窗口位置/大小**随 `ui.json` 持久化：关闭游戏重开后恢复到上次的位置和大小（换分辨率时自动钳制到可见范围；主窗口可拖标题栏移动、拖右下角调整大小）。
  群系列表可在「群系」页拖动列表下方分隔条调整高度（双击恢复 180 px）；NBT 树形编辑滚轮带平滑缓动；
  全局圆角、主题色标题栏/页签/按钮/输入框/滑块/滚动条、深/浅色自适应的提示/错误/成功文字，NBT 选中行随主题色。
- **经典页签排序 / 独立窗口（仅经典页签模式）**：按住页签左右拖动调整顺序；拖出主窗口 → 新窗口；把新窗口的页签或标题栏拖回主窗口 → 合并；
  页签滑动让位、拖动幽灵、窗口淡入与收进页签等动画（受界面动画「导航/页签滑动」与「页面/窗口淡入」开关控制）；独立窗口始终显示在主窗口之上；
  **重置导航栏布局**（设置 → 顶部导航栏）：恢复原始顺序、合并全部独立窗口、回到地图页并清除保存的布局；胶囊导航按住按钮轻微放大（受「导航胶囊滑动 / 页签滑动」控制）。
- **输入法**：编辑器打开时临时关闭 IME，避免中文输入法吞键。

## 注意

- 写操作（群系、HSA、区块复制粘贴、结构、NBT 等）**仅支持单人世界**；联机只读。
- 群系 / HSA 写入后按提示**退出重进**验证；NBT 修改建议每次编辑前先「重新读取」。
- 仅供学习与单机使用；在服务器使用请遵守服务器规则。

## 构建

环境：Windows x64、VS 2022 Build Tools（C++）、LLVM/clang-cl、xmake ≥ 3.1.3、Git。
在仓库根目录执行（`main` 分支 = 1.26.60；`mc-1.26.51` 分支 = 1.26.51）：

```powershell
xmake f -a x64 -m release -p windows --target_type=client -y
xmake
```

产物在 `dist/mods/BediEditor/`。详见 [`docs/BUILD.md`](docs/BUILD.md)（两个分支各一份）。
各版本依赖与本地 `xmake-repo` 说明见该文档。

## 文档

- [`docs/INSTALL.md`](docs/INSTALL.md) — 安装与功能/操作详解
- [`docs/DESIGN.md`](docs/DESIGN.md) — 实现、线程模型、数据格式
- [`docs/BUILD.md`](docs/BUILD.md) — 构建指南
- [`docs/PROVENANCE.md`](docs/PROVENANCE.md) — 来源与许可（含参考项目与依赖许可）
- [`mc-1.26.51` 分支 `docs/PORTING-26.51.md`](https://github.com/Love1sAllYouNeed/BediEditor/blob/mc-1.26.51/docs/PORTING-26.51.md) — 1.26.51 兼容说明
- [`lip.toml`](lip.toml) — lip 包文件（LeviMC 资源页 / LeviLauncher / lip 安装；变体 `""` / `26_60` / `26_51`）
- [`CHANGELOG.md`](CHANGELOG.md) — 更新记录

## 许可与致谢

本项目以 **MIT** 许可开源（见 [`LICENSE`](LICENSE)）。

- 思路/格式参考（未复制代码）：BedrockMap（AGPL-3.0）、bedrock-level（AGPL-3.0）；
  CoralMap（CC0-1.0）的 DX11 Present + ImGui 接入验证；Lamium（LGPL-3.0-only）的客户端 SDK 打包与贴图取色做法。
- 依赖：LeviLamina / LeviBuildScript（LGPL-3.0）、imgui（MIT）、nlohmann_json（MIT）、stb（MIT/Public Domain）、
  LiteLDev/xmake-repo 的包配方（各包遵循其自身许可）等。
- 详见 [`docs/PROVENANCE.md`](docs/PROVENANCE.md) 与编辑器内「关于」页。
