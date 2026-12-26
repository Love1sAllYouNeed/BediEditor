#pragma once

#include <string_view>

namespace bedieditor::nbtzh {

// NBT 树标签的中文注解（参考 Minecraft Wiki《基岩版存档格式》：
// 实体格式 / 方块实体格式 / 物品格式 / level.dat 等）。
// 仅对已收录的常见标签给出注解；未收录的标签不显示注解，不影响原有编辑功能。

enum class NodeKind { Leaf, List, Compound };

struct Info {
    char const* shortZh = nullptr; // 行内显示的简短中文注解（如「坐标」「生命值」）
    char const* detail  = nullptr; // 悬停提示中的详细说明
};

// path: NbtTreeView 的节点路径（如 "Inventory/0/Name"、"Pos/0"、"abilities/flying"）
// name: 节点名（列表元素为 "#0" 等）
Info lookup(std::string_view path, std::string_view name, NodeKind kind);

} // namespace bedieditor::nbtzh
