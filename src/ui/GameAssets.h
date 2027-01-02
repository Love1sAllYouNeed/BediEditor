#pragma once

#include <imgui.h>

#include <filesystem>
#include <string>
#include <vector>

class Block;

// 游戏资源桥接：物品/方块/实体 ID 与中文名、游戏内图标（物品贴图 / 方块等距预览 / 实体外观图）。
// 图标在渲染线程懒加载（解码 + D3D11 纹理上传），每帧有预算；返回 0 表示"加载中或不可用"，
// 调用方应画占位/重试。所有接口可在 UI 线程（渲染线程）调用。
namespace bedieditor::assets {

struct IdEntry {
    std::string id; // 完整命名空间 ID，如 "minecraft:apple" / "minecraft:zombie"
    std::string zh; // 中文名（来自官方 zh_CN.lang 抽取；缺失时为空）
};

// 内置 ID 表（由 zh_CN.lang 生成，见 GameIdTables.inc）；按 id 排序。
std::vector<IdEntry> const& itemIds();
std::vector<IdEntry> const& blockIds();
std::vector<IdEntry> const& entityIds();

// 规范化 ID：去空白、转小写、无命名空间时补 "minecraft:"。
std::string normalizeId(std::string const& raw);
// 去掉 "minecraft:" 前缀（无前缀则原样返回）。
std::string shortId(std::string const& id);

// 中文名；kind = "item" | "block" | "entity"。依次查内置表 → 游戏当前语言 → 返回 id。
std::string zhName(std::string const& id, char const* kind);
std::string itemZh(std::string const& id);
std::string blockZh(std::string const& id);
std::string entityZh(std::string const& id);

// ---- 图标 ----
// 物品图标：优先物品贴图（item_texture.json / textures/items/<short>），方块物品回退为方块等距预览；
// 刷怪蛋回退 <entity>_spawn_egg 或实体外观图。返回 0 表示加载中/缺失。
ImTextureID itemIcon(std::string const& itemId);
// 方块等距预览（顶面 + 左右侧面，由 BlockGraphics 贴图合成 64×64）；返回 0 表示加载中/缺失。
ImTextureID blockIcon(std::string const& blockId);
ImTextureID blockIcon(Block const& block);
// 实体外观图（内置 MCWiki/游戏素材）；玩家用玩家图；缺失时回退刷怪蛋图标，再回退 0。
ImTextureID entityIcon(std::string const& typeName, bool isPlayer = false);

// 纹理原始像素尺寸（用于保持长宽比）；未知返回 (fallback, fallback)。
ImVec2 iconNaturalSize(ImTextureID tex, float fallback = 32.0f);

// 在 [pMin,pMax] 内画图标（可选圆角背景；fit=true 保持长宽比居中；tex==0 画占位）。
void drawIcon(ImDrawList* dl, ImTextureID tex, ImVec2 pMin, ImVec2 pMax, float rounding = 4.0f, ImU32 bg = 0, bool fit = true);
// 行内图标控件：占用 size×size，并前进光标；tex==0 时画占位方框。
void iconWidget(ImTextureID tex, float size = 28.0f);

// ---- 生命周期 / 诊断 ----
void setModDir(std::filesystem::path const& dir);
std::filesystem::path const& modDir();
void frameReset();  // 每帧 UI 之前调用一次（重置解码预算）
void releaseAll();  // 释放全部 GPU 纹理（ImGui/设备销毁前调用）
void clearCaches(); // 清空缓存（资源包切换后可用）
void probe();       // 一次性诊断：资源读取 / 语言 / 注册表 / 图标路径 → 写日志
bool hasProbed();


} // namespace bedieditor::assets
