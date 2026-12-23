#pragma once

#include "ui/NbtTreeView.h"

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
    char        mRawBuf[65536] = {};
    uint64_t    mLoadedFor     = 0; // 已请求/载入的实体 runtimeId
    uint64_t    mLoadedGen     = 0; // 快照 generation
    int         mEditFrame     = 0;
    int         mReloadAt      = -1;
};

} // namespace bedieditor
