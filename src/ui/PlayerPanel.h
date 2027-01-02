#pragma once

#include "ui/NbtTreeView.h"
#include "ui/SnbtEditor.h"

#include <cstdint>

namespace bedieditor {

// 玩家页签：本地玩家信息 + NBT 编辑（树形 / SNBT）
class PlayerPanel {
public:
    static PlayerPanel& getInstance();
    void draw();

private:
    PlayerPanel() = default;

    NbtTreeView mTree;
    SnbtEditor  mSnbt;
    uint64_t    mLoadedFor     = 0;
    uint64_t    mLoadedGen     = 0;
    uint64_t    mFrame         = 0;
    int         mEditFrame     = 0;
    int         mReloadAt      = -1;
    bool        mHasRequested  = false;
};

} // namespace bedieditor
