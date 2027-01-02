#pragma once

#include <cstddef>
#include <string>

// 编辑物品魔咒 id（ench / StoredEnchantments 列表元素内的 id 字段）时的魔咒列表浮层。
//
// 行为参照物品 Name 的自动补全（NameSuggest）：
//   - 输入框激活时在下方（空间不足则上方）弹出魔咒列表（参照 Minecraft Wiki「基岩版数据值 → 魔咒ID」）；
//   - 列表包含数字 ID、中文名与资源标识符；当前值高亮；
//   - 输入数字按 ID 前缀筛选；输入首字母 / 全拼 / 标识符（如 bh、baohu、prot）按名称筛选；
//   - ↑ / ↓ 选择，Tab / Enter 确认，鼠标点击候选应用；Esc 收起；
//   - 应用后把数字写回输入缓冲并返回 value；调用方据此写入 Short/Int 标签并入撤销栈。
//
// 必须在 InputText 之后立即调用（中间不要绘制其它控件），以便读取输入框激活状态与矩形。
namespace bedieditor::enchsuggest {

struct Result {
    bool applied = false; // 本次调用已应用候选（value 为写回的魔咒 ID）
    bool open    = false; // 浮层在本次调用后仍打开
    int  value   = 0;
};

// path 形如 .../ench/0/id、ench/0/id、.../StoredEnchantments/2/id（根路径可在任意层级）。
bool isEnchantIdPath(std::string const& path);

// 在 InputText 之前调用：浮层打开时认领 ↑/↓/Tab/滚轮键（LockThisFrame），
// 让 InputText 不消费上下键（长按不会退出编辑 / 移动光标），滚轮归列表。
void preInputKeys(char const* id);

// buf 为输入框文本缓冲（初始为当前数字的十进制文本）；currentValue 为标签当前值。
Result draw(char const* id, char* buf, size_t bufSize, int currentValue);

// 清空全部浮层状态（关闭弹窗 / 切换页面时可选）。
void reset();

// 上一帧鼠标是否落在浮层上：NbtTreeView 等据此让出滚轮 / 数值框滚轮。
bool overlayConsumesWheel();

} // namespace bedieditor::enchsuggest
