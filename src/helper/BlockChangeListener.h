#pragma once

#include "ui/MapView.h"
#include "world/WorldData.h"

#include <mc/world/level/BlockSourceListener.h>
#include <mc/world/level/BlockSource.h>
#include <mc/world/level/block/Block.h>

namespace bedieditor {

// 监听客户端区块源的方块变化：方块被放置/破坏/编辑后立即标脏对应区块，地图即时刷新
class BlockChangeListener : public BlockSourceListener {
public:
    static BlockChangeListener& getInstance() {
        static BlockChangeListener instance;
        return instance;
    }

    void onBlockChanged(
        ::BlockSource&                 source,
        ::BlockPos const&              pos,
        uint /*layer*/,
        ::Block const&                 block,
        ::Block const&                 oldBlock,
        int /*updateFlags*/,
        ::ActorBlockSyncMessage const* /*syncMsg*/,
        ::BlockChangedEventTarget /*eventTarget*/,
        ::Actor* /*blockChangeSource*/
    ) override {
        if (block.getTypeName() == oldBlock.getTypeName()) return;
        MapView::getInstance().markChunkDirty(pos.x >> 4, pos.z >> 4, world().dimId);
    }
};

} // namespace bedieditor
