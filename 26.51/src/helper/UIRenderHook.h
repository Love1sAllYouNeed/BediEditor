#pragma once

#include "diag/Log.h"
#include "helper/DX11Hook.h"

#include <ll/api/memory/Hook.h>
#include <mc/client/renderer/screen/MinecraftUIRenderContext.h>

#include <mutex>

namespace bedieditor {

inline std::once_flag g_initOnce;

// 在渲染线程（UI 上下文刷文本时）一次性安装 DX11/DX12 Present 钩子
LL_TYPE_INSTANCE_HOOK(
    UIRenderContextFlushTextHook,
    ll::memory::HookPriority::Normal,
    MinecraftUIRenderContext,
    &MinecraftUIRenderContext::$flushText,
    void,
    float                deltaTime,
    std::optional<float> obfuscateSwitchTime
) {
    origin(deltaTime, obfuscateSwitchTime);
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        diag::log("UIRenderContextFlushTextHook: first call, installing DX11 hooks");
    }
    std::call_once(g_initOnce, [] {
        bool ok = DX11Hook::init();
        diag::log("DX11Hook::init() -> %s", ok ? "true" : "false");
    });
}

} // namespace bedieditor
