#pragma once

#include "ui/NbtTreeView.h"
#include "ui/SnbtEditor.h"

#include <cstdint>
#include <string>

namespace bedieditor {

// 实体查看/编辑器：列出附近实体（含玩家），NBT 树形编辑（SP），传送/移除
class EntityInspector {
public:
    static EntityInspector& getInstance();
    void draw();

private:
    EntityInspector() = default;

    uint64_t mSelectedId = 0;
    uint64_t mFrame      = 0;
    bool     mHasList    = false;

    // NBT 编辑状态（来自快照）
    NbtTreeView mTree;
    SnbtEditor  mSnbt;
    uint64_t    mLoadedFor     = 0; // 已请求/载入的实体 runtimeId
    uint64_t    mLoadedGen     = 0; // 快照 generation
    int         mEditFrame     = 0;
    int         mReloadAt      = -1;

    // 选中实体信息缓存：列表刷新后若实体离开 64 格范围，仍用上次读取的信息显示标题，
    // 并继续按 RuntimeID 读取/写入 NBT（不因列表刷新丢失当前选中项）。
    bool        mSelIsPlayer = false;
    std::string mSelTypeName;
    std::string mSelNameTag;
    float       mSelX = 0.0f, mSelY = 0.0f, mSelZ = 0.0f, mSelDist = 0.0f;

    // 实体列表平滑滚动（与 NbtTreeView 相同的滚轮缓动策略；状态自包含）
    uint64_t mLastDrawFrame = 0;    // 上次绘制本页的 ImGui 帧号（切页回来后重置滚动状态）
    bool     mScrollActive  = false;
    float    mScrollShown   = 0.0f; // 当前显示滚动位置
    float    mScrollTarget  = 0.0f; // 目标滚动位置
    float    mLastScroll    = 0.0f; // 上一帧结束时的滚动位置
    float    mLastScrollMax = 0.0f; // 上一帧列表的可滚动最大距离
    bool     mListHovered   = false; // 上一帧鼠标是否悬停在列表上
};

} // namespace bedieditor
