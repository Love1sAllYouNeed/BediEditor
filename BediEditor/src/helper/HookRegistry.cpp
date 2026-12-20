#include "helper/HookRegistry.h"

#include "diag/Log.h"
#include "helper/DX11Hook.h"
#include "helper/PlayerHook.h"
#include "helper/UIRenderHook.h"

#include <ll/api/event/EventBus.h>
#include <ll/api/event/world/ServerLevelTickEvent.h>

namespace bedieditor {

namespace {
ll::event::ListenerPtr s_serverTickListener;
}

void registerAllHooks() {
    diag::log("registerAllHooks: PlayerHook hook()...");
    ClientInstanceUpdateHook::hook();
    diag::log("registerAllHooks: UIRenderContextFlushTextHook hook()...");
    UIRenderContextFlushTextHook::hook();

    // 服务端线程：编辑队列 + 服务端快照 + 结构/区块/HSA 作业
    // （单人世界内嵌服务端有独立线程，服务端 Level/区块源的读写必须在该线程执行）
    diag::log("registerAllHooks: ServerLevelTickEvent listener...");
    s_serverTickListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::world::ServerLevelTickEvent>(
        [](ll::event::world::ServerLevelTickEvent&) { onServerTick(); }
    );
    diag::log("registerAllHooks: done");
}

void unregisterAllHooks() {
    diag::log("unregisterAllHooks: begin");
    if (s_serverTickListener) {
        ll::event::EventBus::getInstance().removeListener<ll::event::world::ServerLevelTickEvent>(s_serverTickListener);
        s_serverTickListener = nullptr;
    }
    ClientInstanceUpdateHook::unhook();
    UIRenderContextFlushTextHook::unhook();
    DX11Hook::shutdown();
    diag::log("unregisterAllHooks: done");
}

} // namespace bedieditor
