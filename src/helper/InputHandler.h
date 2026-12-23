#pragma once

#include <ll/api/event/Listener.h>
#include <mc/client/game/ClientInstance.h>

#include <atomic>
#include <mutex>

namespace bedieditor {

// 输入转发：LL 的按键/鼠标事件 → ImGui IO；编辑器打开时屏蔽游戏输入
class InputHandler {
public:
    static void registerListeners();
    static void unregisterListeners();

    static void setClientInstance(ClientInstance* ci);

    // 每帧在 ImGui::NewFrame 前调用：喂鼠标位置/按键/滚轮
    static void feedIo();

    static void openEditor();
    static void closeEditor();

    // 窗口关闭后的状态恢复（Esc/M/X 三路共用）：
    // 软件光标立即关闭（渲染线程安全）；grabMouse 延后到游戏线程执行
    static void restoreMouseState();
    static void acquireMouseState();

    // 游戏线程（PlayerHook）每帧调用：执行待处理的 grabMouse
    static void processPendingGrab();

private:
    static ll::event::ListenerPtr s_keyListener;
    static ll::event::ListenerPtr s_mouseListener;
    static ClientInstance*        s_clientInstance;
    static std::mutex             s_wheelMutex;
    static float                  s_wheelDelta;
    static bool                   s_mouseDown[3];
    static std::atomic<bool>      s_pendingGrab;
};

} // namespace bedieditor
