# Provenance（来源与许可记录）

BediEditor 自身许可证：MIT（`LICENSE`）。

## 规则

- **不复制 AGPL 代码**：BedrockMap 与 bedrock-level 均为 AGPL-3.0。本工程只参考其
  *文档*（键格式、子区块/调色板编码说明），所有解析逻辑按文档重新实现。
- **技术方案来源**：以下项目仅作方案参考（研究后自写实现）：
  - CoralFans-Dev/CoralMap（CC0-1.0，公有领域）：DX11/DX12 Present 钩子 + ImGui
    接入、客户端区块读取、地图取色的工程验证。其代码为公有领域，但本工程仍按
    BediEditor 的结构重写，未整段拷贝。
  - amatouhake/Lamium（LGPL-3.0-only）：客户端 SDK 打包做法（官方 release zip +
    dumpbin/lib 生成导入库 + bedrockdata 头文件）与贴图平均色取色的参考；
    `xmake-repo/packages/l/levilamina-client-sdk/xmake.lua` 为本工程自写配方，功能等价；
    贴图取色/群系染色回退等实现按 Lamium 小地图的做法重新编写，未复制其代码。
  - LiteLDev/xmake-repo：`xmake-repo/` 里的通用包配方来自该仓库（各包遵循其自身许可），
    仅做了 URL 镜像（gh-proxy）与版本裁剪；`bedrockdata` 版本表按需增补。
  - LiteLDev/LeviBuildScript：通过 xmake 包正常使用（linkrule/modpacker 规则）。
  - qing85566/ChiyanMap：仅阅读，未使用。
- **数据文件**：`resource/biome_color.json` 等如采用外部数据表须注明来源与许可；
  当前版本未内置外部数据文件。

## 依赖许可摘要

| 依赖 | 许可 | 用途 |
|---|---|---|
| LeviLamina / LeviBuildScript / bedrockdata / prelink | LGPL-3.0 / LGPL-3.0 / 与上游一致 | 模组 SDK 与打包/符号解析规则 |
| imgui | MIT | 游戏内 UI |
| nlohmann_json | MIT | JSON |
| stb (stb_image) | MIT / Public Domain | 贴图 PNG 解码（地图取色） |
| 其余 C++ 依赖（entt/fmt/glm 等） | 各自开源许可 | SDK 头文件传递依赖 |

## 参考链接

- BedrockMap：https://github.com/bedrock-dev/BedrockMap （AGPL-3.0，仅参考其文档/思路，未复制代码）
- bedrock-level：https://github.com/bedrock-level/bedrock-level （AGPL-3.0，仅参考其格式文档，未复制代码）
- CoralMap：https://github.com/CoralFans-Dev/CoralMap （CC0-1.0）
- Lamium：https://github.com/amatouhake/Lamium （LGPL-3.0-only，仅参考做法）
- LeviLamina：https://github.com/LiteLDev/LeviLamina
- xmake-repo：https://github.com/LiteLDev/xmake-repo

## 内置数据与图标资源（v1.9.3 起；v1.9.4 未新增）

- **ID / 中文名内置表**（`src/ui/GameIdTables.inc`，物品 590 / 方块 1006 / 实体 143）：由 Minecraft Bedrock 1.26.60.05 自带资源包 `texts/zh_CN.lang` 的 `item.*.name` / `tile.*.name` / `entity.*.name` 键整理，并按 Minecraft Wiki / 游戏 `blocks.json` 校对 Bedrock 真实 ID（如 `appleEnchanted`、`seaLantern`、`pistonArmCollision` 等 camelCase 保留原样）。仅作为客户端 UI 的中文名与候选列表数据；游戏名称与翻译版权归 Mojang Studios / Microsoft 所有。
- **物品 / 方块图标**：**不随包分发**；运行时通过游戏 `ResourcePackManager` 从当前启用资源包读取 `textures/items/*`、`textures/blocks/*` 贴图并解码（`stb_image`）。内置 127 项命名别名（`src/ui/ItemIconAliases.inc`；v1.9.1 新增 `mutton` / `cooked_mutton` / `salmon` 等）仅把 Bedrock 物品 ID 映射到常见贴图文件名（`bow→bow_standby` 等），不包含图像数据；找不到时回退方块等轴测预览 / 刷怪蛋实体图 / 「?」占位。
- **实体外观图**（`assets/entities/*.png`，135 张、141 条映射）：来自 Minecraft Wiki 实体信息框渲染图（**CC BY-NC-SA 3.0**，署名 / 非商业 / 相同方式共享）与 1 张游戏自带玩家渲染（`minecraftpe/images/steve_forward.png`，© Mojang Studios / Microsoft）；仅用于客户端 UI 图标展示。逐文件来源见 `assets/entities/COVERAGE.md`，许可与修改说明见 `assets/entities/ATTRIBUTION.md`。公开分发资源包时请保留这两份文件并遵守 CC BY-NC-SA 3.0。
- **实体头像**（`assets/entities/heads/*.png`，88 张、90 条映射，v1.9.1）：来自 Minecraft Wiki 实体 Face 图（**CC BY-NC-SA 3.0**；`zh.minecraft.wiki` / `minecraft.wiki`，文件清单见 `assets/entities/HEADS.md`）；实体列表 / 详情 / 刷怪蛋回退优先使用，未配头像回退 `assets/entities/*.png`；`player.png` 取自 Wiki `PlayerSteveFace.png`。
- **1.26.60 方块 ID / 中文名表**（`src/ui/GameIdTables.inc`，1507 条，v1.9.3）：从 Minecraft Wiki「Bedrock Edition data values/Blocks2」（`https://minecraft.wiki/w/Bedrock_Edition_data_values/Blocks2`，2027-01-02 抓取；CC BY-NC-SA 3.0）解析 Block ID 与英文名，再与游戏自带原版 `zh_CN.lang` / `en_US.lang` 的 `tile.*.name` 对照得到中文名；缺失项由 `*_double_slab` / `*_stairs` / 硬化染色玻璃 / 元素等规则派生或保留英文。`src/ui/BlockAliases.inc`（36 条）由旧内置表（1006 条）英文名与 Wiki 新表匹配 + 手工校正生成。
- **魔咒 ID 表**（`src/ui/EnchantIds.inc`，42 条，v1.9.3）：来自中文 Minecraft Wiki「基岩版数据值 → 魔咒ID」（`https://zh.minecraft.wiki/w/基岩版数据值`，2027-01-02 抓取；CC BY-NC-SA 3.0）。
- **搜索拼音 / 重定向**（`src/ui/NameSearch.inc`，v1.9.3）：中文名全拼与首字母由 **pypinyin**（MIT）离线生成后写入源码；重定向词由旧方块 ID/旧中文名/常用简称整理，与游戏资源无关。
- **3D 方块 / 缺失物品渲染图**（`assets/renders/*.png`，69 张、83 条 ID，v1.9.2）：来自 Minecraft Wiki 方块 / 物品渲染图（**CC BY-NC-SA 3.0**；中文 `zh.minecraft.wiki` / 英文 `minecraft.wiki`，文件/页面清单见 `assets/renders/RENDERS.md`）；用于铁砧、砂轮、附魔台、铜傀儡像等 3D 模型方块及旗帜 / 盾牌 / 调试棒 / 木长矛 / 钻石鹦鹉螺盔甲等缺失图标物品，优先于等轴测合成。
- **ID 图标别名表**、实体映射表、头像映射表与渲染图表为本工程脚本生成的静态数据；如后续替换资源包或升级游戏版本，请重新核对 `COVERAGE.md`、`HEADS.md`、`RENDERS.md`、别名表（`BlockAliases.inc`）与 Wiki 数据表（`GameIdTables.inc` / `EnchantIds.inc` / `NameSearch.inc`）。

> v1.9.4（2027-01-02 晚）未新增或修改内置数据表 / 图标 / 渲染图 / 头像资源（仅界面交互与动画调整）；以上数据版本与来源说明继续适用。
