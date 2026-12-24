<p align="center"><img src="logo.png" width="128" alt="BediEditor logo"></p>

# BediEditor 1.4.0（Minecraft 1.26.51 兼容版）

Minecraft Bedrock **LeviLamina Client** 游戏内世界编辑器（原生 C++20 模组，ImGui 界面）。
功能对齐 BedrockMap：地图、群系编辑、HSA（结构刷怪点）、区块复制粘贴、结构导出/导入、
方块实体 / 实体 / 玩家 NBT 编辑；界面设置（深/浅色、主题色、字号、不透明度、动画、导航栏、页面描述、提示框、布局）。

- **本分支**：`mc-1.26.51`（根目录布局；26.60 主线在 [`main`](https://github.com/Love1sAllYouNeed/BediEditor/tree/main) 分支）
- **兼容版本**：Minecraft **1.26.51.x** + LeviLamina Client **26.51.9**
  （对应发布包 `BediEditor-v1.4.0-mc1.26.51-ll26.51.9.zip`，与 26.60 构建在同一个 Release）
- 本版 DLL SHA-256：`A658CB2662C75E6842B184C36803905B3B1A7B27BB1AA72EBB054957B1D8E942`
- 与 `main`（26.60）的功能/源码差异只有 2 个文件（客户端钩子入口、`BlockType::mMaterial` 兼容），
  详见 `docs/PORTING-26.51.md`。

## 安装

### LeviLauncher / LeviMC 或 lip（推荐）

- **LeviLauncher**：资源中心 → **LeviMC** → 搜索 `BediEditor` → 选择实例安装。默认变体为 1.26.60 构建；**1.26.51 实例请在模组页面把变体切到 `26_51`**。
- 仓库账号已由 `damnminecraftxyzxyzxyz-ship-it` 改名为 `Love1sAllYouNeed`（旧链接重定向）；lip 包 ID / 资源页地址沿用旧用户名以保持稳定。
- **lip**：`lip install github.com/damnminecraftxyzxyzxyz-ship-it/BediEditor`（默认 1.26.60）或 `lip install github.com/damnminecraftxyzxyzxyz-ship-it/BediEditor#26_51`（1.26.51）。
- 资源页：<https://levimc.org/zh-Hans/mods/github.com/damnminecraftxyzxyzxyz-ship-it/BediEditor/>（包文件为仓库根 `lip.toml`，两个变体分别对应 1.26.60 与 1.26.51 构建）。

### 手动安装

1. 把发布包里的 `BediEditor/` 文件夹解压到 LeviLauncher 实例的 `mods/` 目录（最终为 `mods/BediEditor/BediEditor.dll` + `manifest.json`）。
   （只复制 `BediEditor.dll` 与 `manifest.json` 也可以，`docs/` 等是说明文件，不影响加载。）
2. 启动游戏，进入单人世界，按 **M** 打开 / 关闭编辑器窗口。

## 主要功能

- **地图**：2D 俯视地表图，已加载区块（半径 12 区块）自动扫描；地表色 = 方块顶面贴图平均色 × 群系染色 + 高度阴影；
  玻璃/屏障等透视方块会看到下层；区块/坐标/群系着色/网格开关；**左键拖动平移、滚轮缩放**；
  **右键点选方块、右键双击选整区块、右键拖动框选（PS 风格：新建/加选/减选，Shift 加选、Alt 减选）、Ctrl+右键拖动加选框（+Alt 减选框）、Ctrl+右键单击多点选**；
  选区由矩形加 / 减按顺序合成，可拼出任意直角多边形 / 带洞区域（选中区域高亮 + 沿真实轮廓的流动虚线，减选实时挖掉）；方块变化实时刷新；悬停显示坐标/群系/方块名。
- **群系**：地图选方块读取群系；选目标群系后把选区覆盖列的整列群系改为目标群系
  （已加载区块 `_setBiome` + 存盘；未加载区块直接改写 LevelDB Data3D/Data2D）；支持「同时修改未加载区块」。
  **写后需退出重进（或重载区块）生效**，编辑器顶部显示提示。
- **HSA（硬编码结构刷怪区域）**：读取/扫描/单点新增（地图右键选点，默认刷新点 = 方块上方一格）/
  地图 Ctrl+右键多点批量 / 整区块批量 / 区块复制粘贴含 HSA；只写 LevelDB 区块键 57（与 BedrockMap 格式一致），
  **写后需退出重进（或重载区块）生效**。
- **区块**：地图选区块 → 复制 / 粘贴（方块、方块实体、HSA）；需服务端已加载。
- **结构**：选区（X/Z + Y 范围）导出/导入 `.mcstructure`（方块调色板 + 状态 + 方块实体 + 实体）。
- **方块信息**：方块名/坐标/群系 + 方块实体 NBT 树形编辑（搜索、十六进制、行内编辑、多选右键菜单、片段、SNBT 文本；`Ctrl+Z` 撤销 / `Ctrl+Y` 重做 / `Ctrl+C` 复制 / `Ctrl+X` 剪切 / `Ctrl+V` 粘贴 / `Delete` 删除，工具栏也有撤销/重做；粘贴到 List 追加元素、粘贴到 Compound 按同名 key 覆盖；行内输入框宽度自适应字号与数值，数值步进按钮为自绘 -/+ 不挤占输入框）；每个 NBT 编辑界面顶部提示「建议在每次编辑前重新读取一次」。
- **实体 / 玩家**：附近实体列表与 NBT 编辑；本地玩家 NBT 编辑 / 坐标 / 生命等。
- **设置页**：深色 / 浅色模式、主题颜色（8 个预设 + 自定义取色）、字体大小（14–24 px，默认 18，松手后重建微软雅黑字体图集）、背景不透明度（30%–100%，作用于窗口/面板/弹窗/标题栏）、顶部导航栏样式（胶囊导航 / 经典页签，均可点击或按住拖动切换页面）、界面动画开关（主题渐变、页面切换淡入、导航胶囊滑动、窗口淡入、地图平滑缩放与跟随、选框流动虚线、「已修改」闪烁提示；关闭后全部立即切换、虚线静止）；设置即时生效并自动保存到 `mods/BediEditor/ui.json`，换世界/重启保留。
- **输入法**：编辑器打开时自动解除 IME，避免中文输入法吞键。

## 注意

- 除地图/查看外，群系、HSA、区块复制粘贴、结构、NBT 等写操作**仅支持单人世界**（联机只读）。
- 修改世界前请先备份存档；群系/HSA 写入后按提示**退出重进**验证。
- 26.51 分支的离线数据格式核对与**实机验证清单**见 `docs/PORTING-26.51.md`
  （HSA「只写 DB 键 57、游戏仍读取刷怪」在 1.26.60 上实测确认，1.26.51 建议按清单实测一次）。
- 详细操作与机制：`docs/INSTALL.md`、`docs/DESIGN.md`；构建：`docs/BUILD.md`；
  来源与许可：`docs/PROVENANCE.md`；编辑器内「关于」页有完整说明。

## 构建

环境：Windows x64、VS 2022 Build Tools（C++）、LLVM/clang-cl、xmake ≥ 3.1.3、Git。
在仓库根目录（本分支 `mc-1.26.51`）执行：

```powershell
xmake f -a x64 -m release -p windows --target_type=client -y
xmake
```

产物在 `dist/mods/BediEditor/`。详见 `docs/BUILD.md`。

## 许可

MIT（见 `LICENSE`）。参考与致谢见 `docs/PROVENANCE.md` 与编辑器「关于」页。
