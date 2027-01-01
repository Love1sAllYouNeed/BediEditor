#pragma once

#include <ll/api/event/Listener.h>
#include <mc/client/game/ClientInstance.h>

#include <atomic>
#include <mutex>
#include <string>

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
    // ---- 编辑器快捷键捕获（设置页「更改快捷键」）----
    static void        beginKeyCapture();
    static void        cancelKeyCapture();
    static bool        isCapturingKey();
    static int         takeCapturedKey(); // 返回捕获到的 Win32 虚拟键码并清零；0=无/已取消
    static std::string keyDisplayName(int vk);
    // 请求关闭：动画开启时先播放关闭淡出（鼠标状态延后到淡出结束由 EditorWindow 恢复）；动画关闭时立即关闭
    static void closeEditor();

    // 关闭完成后的状态恢复（X / Esc / 快捷键三路共用；关闭淡出时由 EditorWindow::finalizeClose 调用）：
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
