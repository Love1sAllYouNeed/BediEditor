#pragma once

#include "diag/Log.h"
#include "helper/BlockChangeListener.h"
#include "helper/DX11Hook.h"
#include "helper/InputHandler.h"
#include "ui/MapView.h"
#include "world/ChunkOps.h"
#include "world/EditQueue.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <ll/api/memory/Hook.h>
#include <mc/client/game/ClientInstance.h>
#include <mc/client/player/LocalPlayer.h>

namespace bedieditor {

// 钩 ClientInstance::update：追踪进世界/换维度，提供玩家位置与世界数据源
LL_TYPE_INSTANCE_HOOK(
    ClientInstanceUpdateHook,
    ll::memory::HookPriority::Normal,
    ClientInstance,
    &ClientInstance::$update,
    bool,
    bool isInitFinished,
    bool allowGameUpdate
) {
    static bool s_firstLogged = false;
    if (!s_firstLogged) {
        s_firstLogged = true;
        diag::log("ClientInstanceUpdateHook: first call");
    }

    bool result = origin(isInitFinished, allowGameUpdate);

    // 输入法开关（必须在游戏主线程调用；编辑器打开时解除 IME，避免中文输入法吞掉字母键）
    DX11Hook::syncImeWithEditor();

    auto* player          = this->getLocalPlayer();
    bool  isPlayerInWorld = player && this->isWorldActive();

    static bool         s_wasInWorld = false;
    static int          s_dimId      = -1;
    static BlockSource* s_listenerSource = nullptr;

    if (isPlayerInWorld) {
        auto& worldState  = world();
        int   playerDimId = static_cast<int>(player->getDimensionId());

        if (!s_wasInWorld) {
            s_wasInWorld = true;
            s_dimId      = playerDimId;
            diag::log("ClientInstanceUpdateHook: enter world (dim=%d)", playerDimId);

            InputHandler::setClientInstance(this);
            worldState.client  = this;
            worldState.dimId   = playerDimId;
            worldState.inWorld = true;

            MapView::getInstance().onEnterWorld();

            // 方块变化监听：地图实时刷新
            s_listenerSource = currentRegion();
            if (s_listenerSource) {
                s_listenerSource->addListener(BlockChangeListener::getInstance());
            }
        } else if (playerDimId != s_dimId) {
            s_dimId          = playerDimId;
            worldState.dimId = playerDimId;

            if (s_listenerSource) {
                s_listenerSource->removeListener(BlockChangeListener::getInstance());
                s_listenerSource = nullptr;
            }
            s_listenerSource = currentRegion();
            if (s_listenerSource) {
                s_listenerSource->addListener(BlockChangeListener::getInstance());
            }

            MapView::getInstance().onEnterWorld();
        }

        auto const& pos = player->getPosition();
        worldState.playerX = pos.x;
        worldState.playerY = pos.y;
        worldState.playerZ = pos.z;

        MapView::getInstance().onPlayerUpdate();

        // 客户端侧快照（方块名/群系、准星命中）：在客户端线程读客户端数据
        snap::sync();
        // 执行待处理的鼠标抓取（窗口被 X 关闭后恢复）
        InputHandler::processPendingGrab();
    } else {
        if (s_wasInWorld) {
            s_wasInWorld = false;
            s_dimId      = -1;
            diag::log("ClientInstanceUpdateHook: leave world");

            if (s_listenerSource) {
                s_listenerSource->removeListener(BlockChangeListener::getInstance());
                s_listenerSource = nullptr;
            }

            InputHandler::closeEditor();
            InputHandler::setClientInstance(nullptr);

            world().client  = nullptr;
            world().inWorld = false;

            MapView::getInstance().onLeaveWorld();
            ops::clearReloadHint();
        }
    }

    return result;
}

// 服务端线程每帧（ServerLevelTickEvent 监听器调用）：
// 所有对服务端世界（Level / 服务端区块源 / DB）的读写都放在这里，避免在客户端线程跨线程改世界。
inline void onServerTick() {
    static bool s_firstLogged = false;
    if (!s_firstLogged) {
        s_firstLogged = true;
        diag::log("ServerTick: first call");
    }
    // 编辑队列：setBlock / 方块实体 load / 实体传送与移除 / 实体 NBT 写入
    edit::process();
    // 服务端侧快照：方块实体 NBT、实体列表、实体/玩家 NBT、本地玩家
    snap::syncServer();
    // 结构导出导入 / 区块复制粘贴 / HSA 作业（每帧约 3ms 分批）
    ops::process();
}

} // namespace bedieditor
