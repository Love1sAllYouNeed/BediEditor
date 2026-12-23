#pragma once

#include <mc/deps/core/math/Vec3.h>
#include <mc/world/level/BlockPos.h>

#include <cstdint>
#include <mutex>
#include <string>

namespace bedieditor::edit {

// 编辑请求：UI（渲染线程）只入队；游戏线程每帧执行。
// 游戏状态绝不能在渲染线程直接修改（会触发游戏的 0xDEADC0DE 自杀标记）。
struct Request {
    enum class Kind {
        SetBlock,         // text = 方块名
        LoadNbt,          // text = SNBT（方块实体）
        TeleportEntity,   // entityId + target/targetDim
        RemoveEntity,     // entityId
        LoadEntityNbt     // entityId + text = SNBT（实体，含玩家）
    } kind = Kind::SetBlock;

    BlockPos    pos{};
    int         dim       = 0;
    std::string text;
    uint64_t    entityId  = 0;
    Vec3        target{};
    int         targetDim = 0;
};

// 渲染线程调用
void submit(Request&& req);

// 游戏线程（ClientInstance::update 钩子内）每帧调用
void process();

// UI 读取上次执行结果
std::string lastResult();

} // namespace bedieditor::edit
