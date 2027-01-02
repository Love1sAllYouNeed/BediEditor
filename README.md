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
| `main`（本分支） | `""`（默认）、`26_60` | 1.26.60.x | 26.60.x（≥26.60.8） | `BediEditor-v1.9.3-mc1.26.60-ll26.60.x.zip` |
| [`mc-1.26.51`](https://github.com/Love1sAllYouNeed/BediEditor/tree/mc-1.26.51) | `26_51` | 1.26.51.x | 26.51.9 | `BediEditor-v1.9.3-mc1.26.51-ll26.51.9.zip` |

- 两个分支的源码只差 2 个文件（客户端钩子入口、`BlockType::mMaterial` 兼容）；工程、构建命令与文档结构完全相同。
- 两个构建共用同一个版本标签（如 `v1.8.1`，两个 zip 在同一个 Release 中）；26.51 的差异说明、离线数据核对与实机验证清单见 [`mc-1.26.51` 分支的 `docs/PORTING-26.51.md`](https://github.com/Love1sAllYouNeed/BediEditor/blob/mc-1.26.51/docs/PORTING-26.51.md)。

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

下载对应分支/版本的发布包，解压到 `<LeviLauncher 实例>/mods/`（得到 `mods/BediEditor/BediEditor.dll` + `manifest.json` + `assets/entities/` 等；**v1.9.0 起实体外观图在 `assets/entities/`（v1.9.1 起新增 `assets/entities/heads/` 实体头像；v1.9.2 起新增 `assets/renders/` 3D 方块与缺失物品渲染图），请保留整个 `BediEditor/` 文件夹**），
启动游戏进入单人世界，按 **M** 打开 / 关闭编辑器。

## LeviMC / LeviLauncher 模组页面

仓库根部提供 [lip.toml](lip.toml)（lip format 4，包 ID **`github.com/Love1sAllYouNeed/BediEditor`**——v1.5.0 起迁移到新用户名；1.0.1–1.4.0 历史版本已于 2026-12-25 统一归档到该 ID 下（旧 ID 页不再保留）；两个分支内容相同），
供 [levimc.org 资源](https://levimc.org/zh-Hans/mods/) 与 LeviLauncher 的 LeviMC 页面读取：

- 每个变体都有 `side = "client"`、`platform = "win-x64"` 条目（LeviLauncher 只列出/安装含 Windows x64 客户端构建的模组）；
- 变体：`""`（默认）与 `26_60` = 1.26.60 / LL `>=26.60.8 <26.61.0`；`26_51` = 1.26.51 / LL `26.51.*`（依赖 `LeviLamina#client`）；
- 资产为各 Release 里的同名 zip（`type = "zip"`，`place` 到 `mods/BediEditor/`）；`[info] tags = ["utility", "management"]`，图标 `logo.png`；
- 收录：已通过 PR #179 收录；PR #180 把 [`repos.txt`](https://github.com/LiteLDev/liteldev.github.io/blob/main/content/mods/repos.txt) 行更新为 `Love1sAllYouNeed/BediEditor`。
  **包 ID 迁移与历史版本归档已生效（2026-12-25，无需再提 PR）**：新 ID（`github.com/Love1sAllYouNeed/BediEditor`）是唯一正式条目，**1.0.1–1.8.1 中除已撤回的 v1.5.2 外统一列在新页**（v1.5.3 有已知问题，建议用 v1.9.3）（1.0.1–1.4.0 旧标签已改到新 ID 并重新打 tag）；旧 ID 页不再保留（旧地址链接失效）。Launcher 搜索/资源页显示新 ID 的完整版本列表。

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
  每个 NBT 编辑界面顶部提示「建议在每次编辑前重新读取一次」。**数值编辑**：先鼠标点击数字输入框进入编辑（框内有焦点），再滚轮直接加减（Shift 加速：整数 ±10、浮点 ±1、十六进制 ±0x10）；仅悬停不会改值（列表照常滚动，避免误改其它数值）；退出编辑（点其它位置 / Enter / Esc）后恢复普通滚动；行内 `-`/`+` 支持长按连续加减、越按越快（0.35s 后连发，间隔 0.11s→0.025s，步长 1→2→3→5→10；一次长按只记一步撤销）。**标签旁显示中文注解**（参考 Minecraft Wiki《基岩版存档格式》的实体 / 方块实体 / 物品格式：Pos 坐标、Motion 速度、Inventory 物品栏、abilities 玩家能力、ActiveEffects 状态效果、Attributes 属性等），悬停注解看详细说明；工具栏「中文注解」可开关。
- **v1.9.3 新增 / 修复**：方块实体 SNBT 自动换行、搜索改拼音首字母/全拼+重定向（去中文子串）、1.26.60 方块表 1507 条+36 旧别名、草方块/灰度贴图染色与草侧叠加、分隔条移到下沿、提示收纳到悬停、写入/重新读取按钮主题色、魔咒 id 列表（Wiki 0–41）——详见下节「v1.9.3 新增 / 修复」。
- **v1.9.2 新增 / 修复**：实体页性能（O(1) ID / 图标查询）、SNBT 自动换行、tag 编辑区可拖拽高度 / 弹窗随字号缩放、空槽位与已用格数修正、ench 快速添加（追加 id/lvl 的 Compound）、3D 方块与缺失物品 Wiki 渲染图、等轴测 52×60。
- **v1.9.1 新增 / 修复**：物品栏方块图标比例、空槽位 ∅、Damage 元数据语义、tag 提示词悬停与 Ctrl+双击快速添加、实体头像、羊肉 / 铁砧等物品图标、默认鼠标光标大小。
- **v1.9.0 新增**：根标签导出 / 导入、物品栏 / 末影箱快捷编辑、ID 自动补全（图标 + 中文名）、实体 / 方块外观与中文名、界面平滑滚动、地图光标大小 + 预览、窄页按钮自动换行、关闭淡出。
- **设置 / 主题美化**：「设置」页可调 **深色 / 浅色模式**（切换约 0.25s 平滑渐变）、**主题颜色**（8 个预设 + 自定义取色，切换同样渐变）、
  **字体大小**（14–24 px，松手后重建微软雅黑字体图集）、**背景不透明度**（30%–100%）、**顶部导航栏样式**（胶囊导航 / 经典页签）、
  **地图左右键互换（仅地图内）**、**页面描述模式**（保留文字描述 / 精简为悬停提示，默认精简）、**提示框背景不透明度**（仅影响悬停提示，不影响菜单/弹窗）、
  **群系列表高度 / HSA 列表高度**（80–600 px）、**界面动画总开关 + 逐项开关**（主题渐变、页面/窗口淡入与分离·合并、导航胶囊/页签滑动、地图平滑缩放/跟随、
  选框流动虚线、「已修改」闪烁、**界面平滑滚动（列表 / 设置页 / NBT 树）**）、**地图光标大小 50%–200% + 4 格预览**、**默认鼠标光标大小 50%–200% + 3 格预览**；即时生效并自动保存到 `mods/BediEditor/ui.json`。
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

## v1.9.3 新增 / 修复（2027-01-02 晚）

本版修复 2027-01-02 傍晚反馈（26.60 主线与 26.51 兼容版同发）。

- **方块实体 SNBT 自动换行**：方块信息页的方块实体「SNBT 文本」改用与玩家/实体页相同的 `SnbtEditor`：按窗口宽度在安全位置断行、编辑期不重排、写入时去掉字符串外换行（字符串内保留）。读取/写入按钮同步改主题色。
- **搜索改为拼音首字母 / 全拼 + 重定向**（游戏内无输入法，取消中文名子串搜索）：
  - 首字母：`cfk` → 草方块；全拼：`caofangkuai` → 草方块；`shitou` → 石头；`sharp`（魔咒）→ 锋利；
  - 旧 ID / 旧中文名 / 常用简称重定向：`grass`→`grass_block`、`tallgrass`→`short_grass`、`leaves`→`oak_leaves`、`yellow_flower`→`dandelion`、`red_flower`→`poppy`、`shitou`→`stone`、`yuanshi`→`cobblestone`、`shuye`→`oak_leaves`、`cao`→`grass_block` 等 2300+ 条；
  - 精确 ID 优先：`stone` → `minecraft:stone` 排在 `stone_axe` 前；`grass_block` / `oak_leaves` 等直接输入优先；
  - 失焦自动套用：输入 `cfk` 后不按 Tab、直接点「添加到槽位」→ 自动套用 `minecraft:grass_block` 再加入（不再加入字面量 `cfk`）；点击候选 / Enter / Tab / 失焦均可套用；Esc 恢复原文时不套用。
- **1.26.60 方块 ID 表更新（1507 条）**：旧表 1006 条缺少 1.26.60 新 ID（`grass_block`、`stone`、`oak_leaves`、`short_grass`、`tall_grass`、`dandelion`、`poppy`、`oak_planks`、`stone_bricks` 等）。新表来自 Minecraft Wiki「Bedrock Edition data values/Blocks2」（2027-01-02 抓取）+ 原版 `zh_CN.lang` / `en_US.lang`；并生成 36 条旧方块别名（`grass`、`tallgrass`、`leaves`、`leaves2`、`log`、`planks`、`wool`、`carpet`、`yellow_flower`、`red_flower`、`stone_slab` 等）用于中文名 / 图标 / 搜索重定向。修复草方块显示「未知物品 / 缺少中文名」。
- **草方块与 TGA / 染色贴图图标**：
  - 实测资源包把草 / 树叶 / 水等贴图做成**灰度图**，由游戏按群系乘色；图标此前直接显示灰度图，故发灰/发黑。现在 `buildBlockIcon` 按 `BlockType::mTintMethod` 取**当前群系染色**（优先 `BiomeColorSampling` 的 tessellation / map 采样；不在世界时用平原默认值）：草 `(0.57,0.74,0.35)`、树叶 `(0.36,0.68,0.21)` 等；
  - 草方块侧面识别为 **grass_side overlay**（本资源包为灰度半透明 TGA，仅 17.6% 不透明）：先染色再叠到 `dirt` 底的侧面；顶面 grass_top 染色；结果草方块图标为绿顶 + 泥土侧 + 草边；
  - 十字/平面植物（矮草丛、高草丛、花、树苗、火把、锁链等）改为**平面图标**（不再硬合成方块）；树叶为染色后带镂空的立方体；
  - TGA 解码链本身正常：独立用 stb 验证 `grass_side.tga` / `leaves_oak.tga`（16×16、32bpp）可解码；此前问题为缺染色 + 旧表无 `grass_block`（部分走扁平回退）。
- **tag 编辑区下沿分隔条**：拖拽手柄从 tag 标题下移到 tag 树**下沿**；拖动改高度（120–600 px），双击恢复 260，保存 `ui.json invTagHeight`。
- **物品栏 / 末影箱文字提示收纳**：tag 标题从 3 行压缩为 1 行（`display / ench / Unbreakable / Damage` 悬停看说明 + `(?)` 完整说明）；移除「提示：Damage 是元数据…」「Ctrl+双击…」「输入物品 ID 或中文名搜索…」等内联文字，全部并入悬停说明 / placeholder / 按钮 tooltip；空槽位 tag 区仅一行短提示；空槽位 / tag 非 Compound 提示改为标题栏 `(!)` 悬停提示。
- **写入 / 重新读取按钮主题色**：玩家页、实体页、方块实体页的树形页与 SNBT 页共 12 个按钮统一用 `UiTheme::pushAccentButton()`（主题色底 + accentText）。
- **魔咒 id 列表（参照 Wiki）**：新增 `src/ui/EnchantIds.inc`（基岩版魔咒 0–41，来自中文 Wiki「基岩版数据值 → 魔咒ID」，含风爆 38 / 致密 39 / 破甲 40 / 突进 41）与 `EnchantSuggest` 浮层：
  - NBT 树中 `ench` / `StoredEnchantments` / `Enchantments` 列表元素内的 `id`（Short/Int）改为文本输入 + 魔咒列表浮层；当前值高亮；
  - 可按数字 ID / 拼音首字母 / 全拼 / 标识符筛选：`sharp` → `#9 锋利`、`bh` → `#0 保护`、`loot` → `#14 抢夺`、`39` → `#39 致密`；
  - 上下键选择、Tab / Enter 确认、点击应用、失焦自动套用；写入 Short/Int 并入撤销栈；Esc 不套用；
  - 悬停 ench 词与 `(?)` 说明中提及魔咒列表；列表底部操作提示不再用缺字形的 ↑↓（改「上下键」）。

### v1.9.3 验证与已知限制

- 实机（26.60 `BediT87` = 19:12 `testFOR` 副本）：槽位 6 `minecraft:grass_block` 头部图标为绿顶 + 泥土侧 + 绿边（材质正确），中文名「草方块」；新添加的 `grass_block`（槽 9）网格图标同样正确；平铺的 `oak_leaves` / `short_grass` / `dandelion` 候选图标已染色/平面化。
- 搜索：`cfk` → 草方块（grass_block）；`tallgrass` → 矮草丛（short_grass）；`shitou` → 石头（stone）；`grass` → grass_block 首位（其后 grass_path / short_grass / tall_grass / seagrass）；`stone` → `minecraft:stone` 首位（后接 stone_axe / stone_hoe / stone_pickaxe…）；`cfk` 后直接点「添加到槽位」→ 自动加入 `minecraft:grass_block`（已用 9 格）。
- 魔咒：魔咒列表显示 42 条（#0 保护 … #8 水下速掘）；`sharp` → `#9 锋利`，Enter 应用后 id 由 0 → 9；`loot` → `#14 抢夺`，鼠标点击后 id → 14；中途曾因 InputText 当帧锁定 Enter（IsKeyPressed 当帧为 false）导致不应用，已改为「Enter/Tab/失焦自动套用 + 原始按键兜底」并复测通过。
- 分隔条：下沿拖动 357 → 433（`ui.json invTagHeight=433`）；**双击恢复 260 未复测**（拖动后弹窗滚动，双击坐标未命中手柄）；代码路径与拖动共用 hover 判定。
- 方块实体 SNBT：已接入 `SnbtEditor`（与玩家/实体页同路径），**未单独在方块实体上实机验证**（测试副本附近无方便选中的方块实体；玩家页 SNBT 自动换行/写入在 v1.9.2 已验证）。
- 26.51：仅构建验证（同源 + `PlayerHook.h` / `MapView.cpp` 适配）。
- 未逐项：`leaves` 旧物品行移除后候选顺序（重建后未再点选；重定向与去重逻辑已改）、`StoredEnchantments` 路径实机、`Int` 类型魔咒 id 实机、`leaves` 之外的旧别名逐条、其他资源包（非灰度贴图）下的草方块侧面行为（不透明侧面保持预着色、不整体染色）。
- 已知：Wiki Blocks2 含少量技术/未用方块（元素、化学台等），已补「元素：氢」等中文名或保留英文/技术名；9 条 1.26.60 新方块（浮冰砖台阶等）中文名为派生翻译；4 条旧 ID（`disc_press` / `lava_cauldron` / `lockedchest` / `oreRuby`）无对应新 ID，未建别名。
- 测试副本 `BediT87` 已删；`testFOR` 本体未进（本轮仅进入 `BediT87`；`testFOR` level.dat mtime 仍为 19:12，db 17:56）；`witch` 未改；26.60 25 世界；`ui.json` 恢复 19:55 用户状态（activeTab=0 地图、1511,349,1276×1149、字号 24、浅色、cursorScale=0.9、defaultCursorScale=1.55、invTagHeight=357）；26.51 未动；临时脚本/截图清理。

## v1.9.2 新增 / 修复（2027-01-02）

本版修复 2027-01-02 下午反馈（26.60 主线与 26.51 兼容版同发）。

- **实体页性能**：`normalizeId` / 实体中文名改为一次性「小写 → 规范 ID」O(1) 映射（原先每帧每行线性扫物品 + 方块 + 实体共 1739 条并逐条分配小写字符串）；`iconNaturalSize` 改为 SRV → 尺寸 O(1) 缓存。26.60 实测 12 个实体：`EntityInspector` 绘制 11.6 ms/帧 → **0.05 ms/帧**，实体页帧率 **69 → 138 FPS**（游戏内 FPS HUD）。
- **SNBT 自动换行**：SNBT 文本框按当前窗口宽度自动换行（只在空白 / `,` `{` `[` `}` `]` 后断行，不拆 token / 字符串；编辑期间不重排避免光标跳动）；失焦 / 写入时把字符串外换行还原为空格，字符串内换行保留，内容语义不变。
- **物品栏弹窗 / tag 编辑区**：弹窗默认尺寸随字号缩放（20 px：900×820；24 px：1080×984），大字号下字段 / 按钮不再被裁切；tag 编辑区默认 260 px 并新增可拖拽分隔条（120–600 px，双击恢复 260），高度保存到 `ui.json` 的 `invTagHeight`；「已用 N 格」只统计真实物品。
- **空槽位**：缺 `Name` / `air` 的占位条目（Bedrock 玩家 `Inventory` 常见）按空槽位处理：不显示问号 / ∅、不计入已用格数；选中后可直接添加物品，添加时移除该占位条目。空槽位与未知图标不再画 `?`（留空）。
- **ench 快速添加**：Ctrl+双击 `ench`：不存在时创建 `List<Compound>` 并加入 1 条附魔；已存在时向 `ench` 内追加 1 条（不覆盖）。每条含 `id`（魔咒 ID）与 `lvl`（等级）两个 **Short** 标签（默认 `id=0` 保护 / `lvl=1`）；提示与关于页同步。
- **3D 模型方块 / 缺失物品图标**：新增 Minecraft Wiki 渲染图 **69 张 / 83 条 ID**（`assets/renders/`、`src/ui/RenderImages.inc`、`RENDERS.md`）：铁砧（含裂纹 / 损坏变体）、砂轮、附魔台、酿造台、铜傀儡像（各氧化 / 涂蜡变体）、箱子 / 陷阱箱 / 末影箱 / 铜箱子、熔炉 / 高炉 / 烟熏炉、工作台、制图台、制箭台、锻造台、织布机、切石机、堆肥桶、炼药锅、讲台、信标、潮涌核心、重生锚、饰纹陶罐、营火、灯笼、漏斗、发射器、投掷器、侦测器、活塞、阳光探测器、绊线钩、拉杆、宝库、试炼刷怪笼、沉重核心、嘎枝之心、书架、刷怪笼、龙蛋、末地传送门框架、花盆、海泡菜、海龟蛋、嗅探兽蛋、幽匿感测体 / 尖啸体、避雷针、锁链、铁栏杆、火把、红石元件等；以及缺失物品 旗帜 / 盾牌 / 调试棒 / 木长矛 / 钻石鹦鹉螺盔甲。来源与许可见 `assets/renders/RENDERS.md`（CC BY-NC-SA 3.0）。
- **等轴测比例**：未收录渲染图的方块仍用等轴测合成，改为 **52×60**（高 60、宽 52，宽高比 0.867，真等轴测），不再画成 1:1 正方形。

### v1.9.2 验证与已知限制

- 实机（26.60 `BediT87` = `testFOR` 副本，12 个实体）：实体页帧率 69 → 138 FPS，绘制 11.6 → 0.05 ms/帧；物品栏 36 条中 34 条为缺 Name 占位 → `已用 2 格`、空格留白（无 ?/∅）；向空槽位添加铁砧 / 砂轮 / 附魔台 / 铜傀儡像 / 盾牌 / 木长矛 / 钻石鹦鹉螺盔甲 等后图标正常，`已用` 随添加更新（10 格）。
- tag：`ench` 两次 Ctrl+双击 → `ench [2]`，`#0/#1` 均含 `id`(Short)=0、`lvl`(Short)=1；分隔条拖动 260→346，`ui.json invTagHeight=346`；24 px 字号下弹窗 1080×984，字段 / 按钮 / tag 区完整。
- SNBT：玩家 SNBT 在 24 px 字号 / 1768 px 窗口下自动换行显示；**「编辑后失焦 / 写入」的保存路径未逐项实机验证**（实现：失焦时去字符串外换行并重建显示；写入使用还原后的原始文本）。
- 未逐项实机：26.51（仅构建）；双击重置分隔条；`banner` 图标在物品栏实际显示（已收录渲染图；搜索 `banner` 首候选为旗帜图案）；其余 3D 方块逐张。
- 渲染图来自 Minecraft Wiki（Java/基岩渲染，风格与当前资源包材质略有差异）；未收录的物品 / 方块仍可能无图标或走等轴测合成。

## v1.9.1 新增 / 修复（2027-01-02）

本版修复 2027-01-02 反馈的 8 项问题（26.60 主线与 26.51 兼容版同发）。

- **物品栏方块图标压扁 / 偏小**：等轴测方块合成改为 60×60 填满 64×64 画布（顶面 / 侧面各 30 高、宽高 1:1），物品栏小格子里不再显得偏小或压扁；物品图标保持原始宽高比。
- **空槽位空集符号**：网格空槽位绘制自绘空集符号（圆 + 斜杠），选中格与头部大图标使用同一图形；文字处显示「空槽位」（界面字体无 `∅` 字形，直接显示该字符会变成 `?`）。
- **Damage 语义更正**：物品栏顶层 `Damage` 改名「元数据」并加悬停说明（数据值 0–65535，如羊毛颜色 / 药水类型，**不是损坏值**）；损坏值在 `tag` 内的 `Damage`（Int，0 = 全新）。NBT 中文注解同步为「元数据 / 损坏值」。
- **tag 提示词交互**：`display` / `ench` / `Unbreakable` / `Damage` 各自独立悬停提示；悬停时动画加粗、主题色高亮 + 下划线（受界面动画总开关控制）；**按住 Ctrl 双击左键**快速把对应标签添加到 tag 根：`display`→空 Compound、`ench`→`List<Compound>`、`Unbreakable`→Byte 1、`Damage`→Int 0；已存在不覆盖，记一步撤销并在 tag 工具栏显示结果；提示行扩为 3 行。
- **实体头像**：实体列表 / 详情 / 刷怪蛋回退优先使用 Minecraft Wiki 实体头像（Face）：90 条映射 / 88 张 PNG（`src/ui/EntityHeadImages.inc` + `assets/entities/heads/`，含玩家 Steve 头像）；未配头像的实体回退原全身图 / 刷怪蛋；来源与许可见 `assets/entities/HEADS.md`。
- **物品图标修复**：修正羊肉真实 ID（`mutton` 生羊肉 / `cooked_mutton` 熟羊肉；旧 `muttonRaw` / `muttonCooked` 仍可识别并显示中文名）；新增 `mutton` / `cooked_mutton` / `salmon` 等图标别名；方块贴图路径回退（`blocks/` ↔ `blocks/redstone/`、`_damaged_0` 基础名）修复铁砧 `anvil`，并加平面贴图兜底；探针 `anvil` / `mutton` / `cooked_mutton` / `salmon` / `oak_planks` / `enchanting_table` / `crafting_table` / `furnace` 全部命中。
- **默认鼠标光标大小**：设置 →「默认鼠标光标」50%–200%（5% 步进，默认 100%）调整箭头 / 文本 I 型 / 窗口缩放光标，3 格实时预览；`ImGuiStyle::MouseCursorScale` 软件光标缩放，写入 `ui.json` 的 `defaultCursorScale`；主窗口 / 独立窗口边缘悬停显示缩放光标（弹窗打开时不误显）；地图选区光标仍由「地图光标」单独控制。
- **其他**：版本 1.9.1；关于页 / README / INSTALL 同步；空槽位大图标改用主题底色。

### v1.9.1 验证与已知限制

- 实机（26.60 `BediT86` 副本）：资源探针 `entityHeads=90`；`anvil` / `mutton` / `cooked_mutton` / `salmon` / `oak_planks` / `enchanting_table` / `crafting_table` / `furnace` 图标全部命中；物品栏网格 / 头部 ∅、`mutton` 补全「生羊肉 / 熟羊肉」+ 图标、`anvil` 补全「铁砧」+ 图标；`元数据` 标签 / 提示 / `tag/Damage` 损坏值说明；`display` / `ench` / `Unbreakable` / `Damage` 各自悬停提示与动画高亮；Ctrl+双击添加 `Unbreakable` / `ench` / `Damage`（已存在时提示不覆盖）；实体页头像（玩家 / 岩浆怪 / 炽足兽 / 恶魂等）；默认光标 100%→135%（`ui.json defaultCursorScale=1.35`）、3 格预览、箭头 / 搜索框 I 型 / 窗口边缘 ↔ 缩放光标。
- 未逐项实机：26.51（仅构建验证，同源 + `PlayerHook.h` / MapView 材质适配）；EnderChest 空槽位、其余头像逐张显示、更多方块物品等距预览；物品栏修改仅内存验证，未写入世界。
- 已知限制：`banner`、`wooden_spear` 等新物品在已装资源包中确实没有贴图，仍显示「?」占位；90 条头像之外的实体回退全身图 / 刷怪蛋；界面字体无 `∅` 字形，文字用「空槽位」、图形为自绘空集符号。

## v1.9.0 新增（2027-01-02）

- **实体 / 玩家根标签**：NBT 树顶部新增「根标签」行（显示根 Compound 与子标签数）；根标签可「导出为片段」（`snippets/root_*.json`，带 `root: true`）与「导入根标签」：导入无名称 Compound 时先弹窗要求输入标签名（拒绝空名 / `/`），作为所选 Compound 的子标签插入，并记一步撤销。
- **快捷物品栏 / 末影箱编辑器**：`Inventory` / `EnderChestInventory` 行旁新增「打开物品栏 / 打开末影箱」按钮，打开精简版游戏风格物品栏（游戏内物品图标、36 / 27 格、快捷栏分隔）；左下角显示 `Slot` 值；左键选中格子后可改物品 ID（带补全）、数量、Damage，并在下方直接编辑物品 `tag`；支持应用 / 重置 / 添加 / 删除，切换格子或关闭时自动应用未提交修改；所有修改只写入内存 NBT，仍需在 NBT 页「写入 NBT」。
- **ID 自动补全**：编辑物品 `Name` / 实体 `identifier` / 方块 `id` 等字段时弹出浏览器式候选列表（物品 / 方块 / 实体内置表；图标 + `minecraft:id` + 中文名）；输入过滤、↑↓ 切换、Tab 确认、Enter / 鼠标点击套用、Esc 收起、滚轮滚动；`display/Name` 自定义名不触发。
- **实体 / 方块外观与中文名**：实体列表每行显示 40px 外观图 + 中文名 + ID + 距离（玩家显示「[玩家]」与游戏渲染图），详情 64px；方块信息显示等轴测方块预览 + 中文名；方块实体另有预览。实体图 141 条映射（135 张 PNG；Minecraft Wiki CC BY-NC-SA 3.0 + 游戏玩家渲染，见 `assets/entities/ATTRIBUTION.md` / `COVERAGE.md`）；v1.9.1 起优先使用 90 条映射 / 88 张 Wiki 头像（`assets/entities/heads/`，见 `HEADS.md`）；中文名取自游戏 `zh_CN.lang`（内置表：物品 590 / 方块 1006 / 实体 143 条）。
- **界面平滑滚动**：主窗口、设置页、群系列表、HSA 列表 / 扫描结果、NBT 树统一缓动滚动（`1-exp(-dt*14)`，阈值与上帧滚动范围钳制；左键、文本输入、弹窗、Ctrl+滚轮让位；设置项「界面平滑滚动（列表 / 设置页 / NBT 树）」）；独立窗口页面级内容仍为原生滚动。
- **地图光标大小**：设置 →「地图光标」50%–200% 滑块（5% 步进，默认 100%），下方实时预览 4 种光标（选区 / 加选 / 减选 / 移动）；仅影响地图自绘光标，与拖动 1.08× 高亮相乘，热点仍锚定鼠标；保存到 `ui.json` 的 `cursorScale`。
- **窄页面自动换行**：主窗口 / 设置 / 区块(HSA) / 群系 / 结构 的按钮与复选框在行宽不足时自动换行（`ui/UiLayout.h`），不再被右侧边框遮住；设置页长说明自动折行；HSA 行重排并保留完整悬停提示。
- **关闭淡出**：通过 X / Esc / 快捷键关闭编辑器时 0.20s 淡出（主窗口 + 独立窗口 + 自绘内容统一遮罩，关闭期间屏蔽交互；淡出中再按快捷键取消并淡回）；关闭「界面动画」时仍为立即关闭；物品栏弹窗会在关闭 / 切页 / 折叠时安全清理（外部关闭与补全重置改为渲染线程处理，避免与游戏输入线程竞态）。
- **图标与数据**：物品图标运行时从游戏资源包读取，内置 127 项 Bedrock 命名别名（`bow→bow_standby`、`golden_apple→apple_golden`、`acacia_boat→boat_acacia`、`wooden_sword→wood_sword`、`light_gray_dye→dye_powder_silver` 等）；方块预览用顶面 + 侧面贴图合成等轴测方块；未命中图标显示「?」占位，仍可编辑。

### v1.9.0 验证与已知限制

- 实机（26.60 `BediT85` 副本）：根标签导出 / 导入（含命名弹窗）；物品栏弹窗（网格 / 图标 / 选格 / 补全候选 Tab 套用 / 添加 / 删除 / 自动应用 / 关闭）；实体列表与详情、方块预览、设置光标滑块与 4 光标预览、窄窗口换行、关闭淡出；图标别名探针 16/16 命中。
- 未逐项实机：方块实体预览（需含方块实体的方块；与方块预览共用 `blockIcon` 路径）、平滑滚动的主观流畅度、HSA / Chunk 窄窗换行逐按钮、26.51 实机（同源已构建）。
- 玩家物品栏修改仅内存验证（未写入世界；测试副本已删）。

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
- [`docs/PROVENANCE.md`](docs/PROVENANCE.md) — 来源与许可（含参考项目、依赖许可、实体图与内置数据说明）
- [`assets/entities/ATTRIBUTION.md`](assets/entities/ATTRIBUTION.md) / [`COVERAGE.md`](assets/entities/COVERAGE.md) — 实体外观图来源、许可（CC BY-NC-SA 3.0）与逐实体覆盖清单
- [`mc-1.26.51` 分支 `docs/PORTING-26.51.md`](https://github.com/Love1sAllYouNeed/BediEditor/blob/mc-1.26.51/docs/PORTING-26.51.md) — 1.26.51 兼容说明
- [`lip.toml`](lip.toml) — lip 包文件（LeviMC 资源页 / LeviLauncher / lip 安装；变体 `""` / `26_60` / `26_51`）
- [`CHANGELOG.md`](CHANGELOG.md) — 更新记录

## 许可与致谢

本项目以 **MIT** 许可开源（见 [`LICENSE`](LICENSE)）。

- 思路/格式参考（未复制代码）：BedrockMap（AGPL-3.0）、bedrock-level（AGPL-3.0）；
  CoralMap（CC0-1.0）的 DX11 Present + ImGui 接入验证；Lamium（LGPL-3.0-only）的客户端 SDK 打包与贴图取色做法。
- 依赖：LeviLamina / LeviBuildScript（LGPL-3.0）、imgui（MIT）、nlohmann_json（MIT）、stb（MIT/Public Domain）、
  LiteLDev/xmake-repo 的包配方（各包遵循其自身许可）等。
- **实体外观图**（`assets/entities/*.png`）：Minecraft Wiki 渲染图（CC BY-NC-SA 3.0）+ 1 张游戏玩家渲染；仅用于本地 UI 图标，详见 [`assets/entities/ATTRIBUTION.md`](assets/entities/ATTRIBUTION.md)。物品 / 方块图标在运行时从游戏资源包读取，不随包分发；中文名与 ID 候选取自游戏 `zh_CN.lang` 与 Wiki 校对。
- 详见 [`docs/PROVENANCE.md`](docs/PROVENANCE.md) 与编辑器内「关于」页。
