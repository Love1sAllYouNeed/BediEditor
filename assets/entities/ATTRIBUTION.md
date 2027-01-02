# 图标来源与许可（Attribution）

`src/ui/EntityImages.inc` 引用的 `assets/entities/*.png`（全身外观图）与 `src/ui/EntityHeadImages.inc` 引用的 `assets/entities/heads/*.png`（头像）仅用于 BediEditor 本地界面中的实体图标显示（非商业、离线静态资源）。

## 1) Minecraft Wiki 渲染图

- 来源：Minecraft Wiki — https://minecraft.wiki （页面/文件标题见 `COVERAGE.md` 表格）
- 许可：CC BY-NC-SA 3.0 — https://creativecommons.org/licenses/by-nc-sa/3.0/
- 说明：图标为 Wiki 实体信息框渲染图（`pageimages` 缩略图，约 200 px 宽）；部分为 GIF 动图，本项目仅取首帧并转为 PNG；均去除全透明边缘、保留透明背景，宽度缩放至 ≤200 px。
- 原始文件/页面列表：见 `COVERAGE.md` 的“全部已配图实体”表（`Minecraft Wiki — <页面或 File: 标题>`）。
- 修改：裁剪透明边距、缩放、GIF 取首帧、WebP 转 PNG；未修改图像内容。

## 2) Minecraft Bedrock 游戏素材

- `player.png`：来自游戏安装的 `minecraftpe/images/steve_forward.png`（Minecraft Bedrock 1.26.60.05；© Mojang Studios / Microsoft），仅用于玩家（`minecraft:player`）图标。
- 游戏 `minecraftpe/images` 中另有 `alex_forward.png`、`creeper_forward.png`、`pig_forward.png`、`chicken_forward.png`、`wolf_forward.png`、`zombie_pig.png`、`ender_dragon.png`、`cake_forward.png`；本次为与其他实体风格统一，除玩家外均使用 Wiki 渲染图，未采用这些文件。
- 若后续改用上述游戏素材，请在本文件补充对应条目；游戏素材版权归 Mojang/Microsoft 所有，仅限本地展示。

## 3) 实体头像（Face，v1.9.1 新增）

- 位置：`assets/entities/heads/*.png`（88 张）；映射：`src/ui/EntityHeadImages.inc`（90 条）；文件/来源清单见 `HEADS.md`。
- 来源：Minecraft Wiki 实体 Face 图（中文 `zh.minecraft.wiki` / 英文 `minecraft.wiki`）；许可 **CC BY-NC-SA 3.0** — https://creativecommons.org/licenses/by-nc-sa/3.0/
- 处理：下载缩略图（宽 ≤160 px）、转 PNG（保留透明通道）；未修改图像内容。
- 使用：实体列表 / 详情 / 刷怪蛋回退优先显示头像；未配头像的实体回退 `assets/entities/*.png` 全身图或刷怪蛋。
- 玩家头像 `player.png` 来自 Wiki `PlayerSteveFace.png`（CC BY-NC-SA 3.0）。

## 4) 3D 方块 / 缺失物品渲染图（v1.9.2 新增）

- 位置：`assets/renders/*.png`（69 张）；映射：`src/ui/RenderImages.inc`（83 条 ID）；来源清单见 `assets/renders/RENDERS.md`。
- 来源：Minecraft Wiki 方块 / 物品渲染图（中文 `zh.minecraft.wiki` / 英文 `minecraft.wiki`）；许可 **CC BY-NC-SA 3.0**。
- 处理：取页面首图（GIF 取首帧）、裁透明边、等比缩放至最长边 ≤160 px、转 PNG；未修改图像内容。

## 5) 1.26.60 方块 / 魔咒数据与拼音（v1.9.3 新增）

- **方块 ID / 中文名表**（`src/ui/GameIdTables.inc` 1507 条、`src/ui/BlockAliases.inc` 36 条）：方块 ID 与英文名取自 Minecraft Wiki「Bedrock Edition data values/Blocks2」（`https://minecraft.wiki/w/Bedrock_Edition_data_values/Blocks2`，2027-01-02 抓取；**CC BY-NC-SA 3.0**），中文名对照游戏自带原版 `zh_CN.lang` / `en_US.lang` 生成；少量新方块中文名为规则派生 / 保留英文。
- **魔咒 ID 表**（`src/ui/EnchantIds.inc` 42 条）：取自中文 Minecraft Wiki「基岩版数据值 → 魔咒ID」（`https://zh.minecraft.wiki/w/基岩版数据值`，2027-01-02 抓取；**CC BY-NC-SA 3.0**）。
- **拼音 / 重定向**（`src/ui/NameSearch.inc`）：中文名拼音由 pypinyin（MIT）离线生成；重定向词为旧 ID / 旧名 / 常用简称，无版权内容。
- 以上为数据表（非图像资源）；随本 Mod 一并按 CC BY-NC-SA 3.0 署名共享，使用时请保留本文件与 PROVENANCE.md。

## 6) 使用限制

- 所有图片仅用于 BediEditor 客户端本地 UI 的实体图标显示，不用于再分发、商业用途或暗示 Mojang/Minecraft Wiki 认可。
- 若公开分发本模组资源，请遵守 CC BY-NC-SA 3.0（署名、非商业、相同方式共享）并保留本文件、`COVERAGE.md`、`HEADS.md`、`renders/RENDERS.md` 与 `docs/PROVENANCE.md`。

生成时间：2027-01-01 23:39 (Asia/Shanghai)；v1.9.1 补充头像说明：2027-01-02；v1.9.2 补充渲染图说明：2027-01-02；v1.9.3 补充方块 / 魔咒数据与拼音说明：2027-01-02
