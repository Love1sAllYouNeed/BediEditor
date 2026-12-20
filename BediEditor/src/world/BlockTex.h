#pragma once

#include <mc/deps/core/math/Color.h>
#include <mc/world/level/block/Block.h>

namespace bedieditor::tex {

// 方块顶面贴图平均色（BedrockMap / Lamium 小地图方案：贴图平均色 × 群系染色）。
// 贴图从当前资源包栈读取并解码（stb_image），按 alpha 加权求平均；结果按贴图路径缓存。
enum class Status { Ok, Missing, Pending };

struct Result {
    Status     status = Status::Missing;
    mce::Color color{}; // Status::Ok 时有效（0..1）
};

// 取方块顶面贴图平均色；缓存未命中且本帧加载预算用完时返回 Pending（调用方稍后重扫该区块）
Result blockTopColor(Block const& block);

// 每帧（onPlayerUpdate）开始时调用：重置贴图加载预算
void frameReset();
// 进入/离开世界时调用：清空贴图与方块状态缓存
void clearCache();
// 诊断日志计数（首次若干次贴图加载）
void logSummary();

} // namespace bedieditor::tex
