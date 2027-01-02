#pragma once

#include "ui/GameAssets.h"

#include <cstddef>
#include <vector>

// 编辑物品 / 方块 / 实体 ID 时的浏览器式自动补全浮层（候选词左侧带游戏内图标 + 中文名）。
//
// ================================ 调用方式 ================================
// 必须在输入框的 InputText(...) 之后立即调用（中间不要绘制其它控件），以便本函数读取该
// 输入框的激活状态（IsItemActive）、屏幕矩形（GetItemRectMin/Max）与内部文本状态：
//
//     char buf[160] = "minecraft:apple";
//     ImGui::SetNextItemWidth(-FLT_MIN);
//     bool changed = ImGui::InputText("##itemId", buf, sizeof(buf));
//     auto sr = bedieditor::suggest::draw("inv.item.id", buf, sizeof(buf), bedieditor::suggest::Kind::Item);
//     // 提交规则（重要）：先 draw()，再提交！
//     if (sr.applied || changed || ImGui::IsItemDeactivatedAfterEdit()) {
//         // 用 buf 提交（写入 NBT / 标记修改 / 记录撤销）。sr.applied 时 buf 已经是候选 ID，
//         // 即使 InputText 本次没有返回 changed（Tab 保持激活、Enter / 鼠标点击会失焦）也必须提交。
//     }
//
// 为什么必须先 draw() 再提交：
//   - Tab 应用候选时输入框保持激活，ImGui 内部文本通过 ReloadUserBufAndSelectAll 重载，
//     InputText 不会返回 changed，只能靠 Result::applied 得知这次改动。
//   - Enter / 鼠标点击应用候选时输入框会失焦，InputText 会先把它自己的旧文本写回 buf；
//     本函数随后覆盖为候选 ID，并抑制 ImGui 下一帧用旧文本回写（内部 InputTextDeactivatedState），
//     调用方应在本帧用 Result::applied（或 deactivation）提交新的 buf。
//   - 与 NbtTreeView 行内字符串编辑配合时：请在 draw() 之后统一判断
//     `sr.applied || changed || ImGui::IsItemDeactivatedAfterEdit()` 再写入绑定值 / 记录撤销 / 清理缓冲。
//
// ================================ 交互行为 ================================
//   - 输入框激活时在下方（下方空间不足时改到上方）弹出候选列表；随输入实时过滤（忽略大小写，
//     忽略 minecraft: 前缀；支持 ID 精确 / 前缀 / 下划线分词前缀 / 子串、中文名拼音首字母与全拼，
//     以及旧 ID / 旧中文名 / 常用简称重定向（如 grass→grass_block、tallgrass→short_grass、shitou→stone）；
//     精确匹配与重定向优先。不再做中文名子串搜索（游戏内无法输入中文）。
//   - 输入为空时显示常用 ID（popular 优先，其后按 ID 表顺序），最多 80 项；候选总数最多 80 项。
//   - 候选表：Item = 物品表 + 方块表（去重合并；物品栏里的方块物品如 stone / oak_planks 也能搜到，
//     方块条目使用方块图标）；Block = 方块表；Entity = 实体表；Auto = Item。
//   - 上下键移动高亮（不移动文本光标），Enter / Tab 应用高亮候选并收起列表；鼠标左键点击候选应用；
//     失焦时若已输入筛选文本（与激活时不同）且仍有候选，自动套用当前高亮候选（Esc 恢复原文时不套用）。
//   - 候选左侧 20–24px 图标（itemIcon / blockIcon / entityIcon；0 时画占位），右侧中文名。
//   - 输入框保持焦点：浮层是独立的 NoFocusOnAppearing 浮动窗口（不是 Popup，不抢键盘焦点）；
//     Tab / ↑ / ↓ 会取消 ImGui 的键盘导航请求，避免焦点跳到其它控件。
//   - 鼠标点击候选时，InputText 本身会因“点击在输入框外”而失焦（ImGui 固有行为）；点击应用后列表关闭。
//   - Tab 应用后列表保持关闭（即使输入框仍聚焦），直到继续输入、再次点击输入框、重新激活输入框
//     或按 ↑ / ↓，避免刚选完又立即弹出。
//   - Esc 收起列表（不应用；文本由 InputText 自己回退）；鼠标滚轮在列表上滚动候选（滚轮键归浮层，
//     不会带动下层 NBT 树 / 弹窗滚动）。
//   - 没有匹配项时仍显示空列表提示，允许直接输入任意新 ID（Enter 提交原文本）。
//
// ================================ 其它说明 ================================
//   - 每个 id + 当前 ImGui ID 栈维护独立状态（高亮 / 滚动 / 上次几何）；关闭弹窗或切换页面时可调用 reset()。
//   - bufSize 建议 >= 96；若候选 ID 放不下则不会应用（不截断 ID）。
//   - Auto 等同 Item（物品表 + 方块表合并）。只需物品自身（不含方块）时请直接使用 assets::itemIds()；
//     需要纯方块 / 实体候选时传 Block / Entity。
//   - 依赖 imgui_internal.h（ReloadUserBufAndSelectAll / 取消导航请求 / InputTextDeactivatedState），
//     项目 NbtTreeView.cpp 已同样依赖 imgui_internal.h。
namespace bedieditor::suggest {

enum class Kind { Item, Block, Entity, Auto };

struct Result {
    bool applied = false; // 本次调用已把候选 ID 写入 buf（Tab / Enter / 鼠标点击）
    bool open    = false; // 浮层在本次调用后仍打开（下一次调用会继续绘制）
};

// 候选表：Item / Auto → 物品表 + 方块表（去重合并）；Block → blockIds()；Entity → entityIds()。
// 返回的引用在进程生命周期内保持稳定（首次调用时构建并缓存）；用于只读遍历。
std::vector<assets::IdEntry> const& candidates(Kind kind);

// 在 InputText 之前调用：浮层打开时认领 ↑/↓/Tab/滚轮键（LockThisFrame），
// 让 InputText 不消费上下键（长按可在列表中连续切换而不退出编辑 / 移动光标），滚轮归列表。
void preInputKeys(char const* id);

// 紧跟在 InputText 之后调用。id 为稳定的 ImGui ID 后缀（例如节点路径 / 字段名）。
Result draw(char const* id, char* buf, size_t bufSize, Kind kind);

// 清空全部补全状态（关闭弹窗 / 切换页面时可选调用；不调用也不影响正确性）。
void reset();

// 上一帧鼠标是否落在补全浮层上：NbtTreeView 等自定义滚轮逻辑据此让位（避免补全列表滚动时带动下层树）。
bool overlayConsumesWheel();

} // namespace bedieditor::suggest
