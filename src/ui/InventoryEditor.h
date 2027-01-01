#pragma once

#include <functional>
#include <string>

class ListTag;

// 物品栏 / 末影箱快捷编辑器（游戏风格简化网格 + 物品字段 / tag 编辑）。
//
// ================================ 给集成方（NbtTreeView / NBT 根）的说明 ================================
// 典型用法：
//
//   // 1) 在 Inventory / EnderChestInventory 节点旁放按钮；点击时解析 ListTag 并打开编辑器：
//   if (ImGui::SmallButton("编辑物品栏##invBtn")) {
//       if (auto* list = resolveList(root, "Inventory")) {   // 指向 mRoot 内部的 ListTag，必须保持有效
//           bedieditor::inv::open("Inventory", bedieditor::inv::Kind::Inventory, list);
//       }
//   }
//   //   path 只用于显示与日志（"Inventory" / "EnderChestInventory"）；kind 决定格子数量与布局。
//
//   // 2) 每帧在 NBT 树绘制之后调用一次（同一窗口 / 同一 ID 栈层级；弹窗由本模块自己 OpenPopup）：
//   bedieditor::inv::draw(
//       [this](char const* label) { pushUndo(label); },   // 每次修改前调用；由 lead 对 mRoot 做撤销快照
//       [this]() { markDirty(); }                         // 每次修改后调用；由 lead 让 NbtTreeView 标记已修改
//   );
//
// 约定 / 注意：
//   - 弹窗 ID 稳定为 "inventoryEditor"（窗口名称为 "<标题>###inventoryEditor"，可见标题为
//     "物品栏编辑 — 玩家物品栏（Inventory）" 或 "物品栏编辑 — 末影箱（EnderChestInventory）"；
//     同一时间只允许一个实例）。draw() 在 open() 之后自行 OpenPopup + BeginPopupModal，调用方不需要
//     （也不应该）自己 OpenPopup。若需按 ID 判断弹窗，请用 isOpen()，不要硬编码标题串。
//   - 传入的 ListTag* 必须指向 lead 的 NbtTreeView::mRoot 内部、且在编辑器打开期间保持有效。
//     本模块不持有 mRoot 的引用；若 lead 执行撤销 / 重做 / 粘贴 / 重新载入 / 替换根等会改变
//     列表地址或内容结构（非本模块产生的）的操作，请先调用 close()（外部 close 会丢弃未应用的
//     编辑、关闭弹窗并清空指针）。编辑器打开时 NbtTreeView 的键盘快捷键本身也会被模态窗屏蔽。
//     注意：NbtTreeView::drawListElements 会先把列表元素拷成临时 CompoundTagVariant 再绘制，
//     因此“位于列表元素内部”的 Inventory / EnderChestInventory 节点（如 path 含纯数字段 "Players/0/Inventory"）
//     传出的 &list 在该元素绘制结束后会失效。当前 lead 的 NbtTreeView 已对 path 含纯数字段的节点隐藏入口按钮，
//     因此现有集成下 &list 稳定；若另加调用处，请仅在根 / Compound 链上的节点提供入口（或按 path 重新解析 list）。
//   - 同一帧可能有多个 NbtTreeView 实例（主窗口 + 独立窗口页签）调用 draw()：本模块通过弹窗 ID 所属的
//     窗口 ID 栈（owner）判定只在打开它的那棵树里绘制 / 关闭，同一帧其它实例的调用被忽略；owner 连续
//     整帧未绘制时会清理残留模态。若整个编辑器窗口被关闭 / 隐藏而不再有任何 NbtTreeView::draw 调用，
//     请在关闭/隐藏处调用一次 close()，避免隐藏的模态弹窗留在 ImGui 弹窗栈里挡住输入。
//   - 弹窗打开期间模态窗会阻止对 NBT 树的鼠标 / 键盘交互（ImGui 模态行为）。
//   - pushUndo(label) 在每次真正修改列表前调用（标签："物品栏编辑" / "物品栏编辑：添加物品" /
//     "物品栏编辑：删除物品"）；markDirty() 在修改后调用。两个回调都可以为空（std::function 为空时跳过）。
//     若回调内部反过来修改列表 / 关闭编辑器，请自行避免重入；本模块约定回调只做快照与标脏。
//   - 列表所有权仍归 lead：本模块只原地修改 list 的元素（应用修改改写字段；添加 / 删除做
//     push_back / erase），不替换 ListTag 本身。添加时使用 ListTag::add 并确保 mType = Compound。
//   - 用户关闭（底部「关闭」按钮 / Esc）：若有未应用修改，会先自动应用（pushUndo + markDirty）再关闭；
//     应用失败（如 ID 为空）则保持打开并显示错误。外部调用 close() 则直接丢弃未应用修改并关闭。
//   - 切换槽位 / 添加 / 删除前，若有未应用修改会自动应用；应用失败则取消切换并显示错误。
//   - 物品字段写回（保留其它键与已有数值类型）：
//       Name   → String（应用时 normalizeId 规范化）
//       Count  → 保留原有整数类型，否则 Byte（1..255；Byte 按无符号 8 位读写）
//       Damage → 保留 Short/Int/Int64，否则 Short（0..65535；Short 按无符号 16 位读写）
//       Slot   → 原有合法数值类型保持不变；缺失 / 非数值时补 Byte = 当前槽位（槽位本身不提供编辑）
//       tag    → 仅在 tag 树被编辑时写回；空 Compound 则删除 tag；未编辑时原样保留
//     tag 若非 Compound：以空 tag 载入并提示；只有编辑后才替换为 Compound。
//   - 槽位映射：读取每个 Compound 的 Slot（Byte/Short/Int/Int64）；缺失则按列表下标归位；
//     越界 / 非 Compound 条目忽略并在顶部提示；重复槽位只显示第一个、格子上有提示，删除首个后
//     才会显示下一个。
//   - 编辑器内嵌 NbtTreeView 编辑物品 tag（~200–260px 高、整行宽）。本模块会自动对内部 tagTree 调用
//     NbtTreeView::setEmbedded(true)（不触发全局 inv::close / inv::draw / 入口按钮；lead 在
//     loadFromSnbt / clear / restoreSnapshot 中的 inv::close() 已用 !mEmbedded 保护）。
//       * 可用：树工具栏按钮、搜索、中文注解、行内编辑、右键菜单（复制 / 粘贴 / 删除 / 添加子标签 /
//         导出 / 导入片段）、数值框滚轮、平滑滚动；lead 已把树内的弹窗判定改为 hasPopupAboveCurrentBegin()，
//         模态弹窗本身不再被误判为“有弹窗打开”。
//       * 可能不生效：NbtTreeView 自带的键盘快捷键（Ctrl+Z / Ctrl+C / Delete 等）——handleShortcuts 还要求
//         树窗口聚焦，模态弹窗内焦点属于弹窗；请用工具栏「撤销 / 重做」或右键菜单。行内编辑 Ctrl+C/V 仍可用。
//   - Esc 只在「没有输入框激活、没有嵌套弹窗（NbtTreeView 的右键菜单 / 小模态窗）」时关闭编辑器，
//     避免与输入框回退、右键菜单关闭冲突。
//   - 尺寸：默认约 900×640（随视口收缩，可拖动改变大小，约束 700×520..视口-24）；窄窗口下网格与字段区
//     纵向排列且正文可滚动，约 700×520 仍可用。
//   - 仅修改内存中的 NBT 列表；仍需 lead 在 NBT 页执行「写入」才会作用于世界。
namespace bedieditor::inv {

enum class Kind { Inventory, EnderChest };

// 请求打开（path 仅用于显示 / 日志；list 必须有效并保持有效直到 close）。若弹窗已打开则替换为新的目标。
void open(std::string const& path, Kind kind, ListTag* list);

// 是否处于打开状态（open() 之后、用户或外部 close() 之前）。
bool isOpen();

// 外部关闭：丢弃未应用修改、关闭弹窗、清空列表指针（不会调用 pushUndo / markDirty）。
// 在 lead 的 NbtTreeView 撤销 / 重做 / 粘贴 / 重新载入前调用。
void close();

// 绘制（lead 每帧在 NBT 树之后调用；关闭状态下立即返回）。pushUndo / markDirty 可为空。
void draw(std::function<void(char const*)> pushUndo, std::function<void()> markDirty);

} // namespace bedieditor::inv
