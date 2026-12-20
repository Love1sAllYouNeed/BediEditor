#include "helper/InputHandler.h"

#include "diag/Log.h"
#include "helper/DX11Hook.h"
#include "ui/EditorWindow.h"
#include "world/WorldData.h"

#include <ll/api/event/EventBus.h>
#include <ll/api/event/input/KeyInputEvent.h>
#include <ll/api/event/input/MouseInputEvent.h>

#include <imgui.h>

#include <windows.h>

namespace bedieditor {

namespace {
constexpr int kToggleKey = 0x4D; // 'M'
constexpr int kEscapeKey = 0x1B; // VK_ESCAPE
constexpr int kMouseVk[3] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};
} // namespace

ll::event::ListenerPtr InputHandler::s_keyListener;
ll::event::ListenerPtr InputHandler::s_mouseListener;
ClientInstance*        InputHandler::s_clientInstance = nullptr;
std::mutex             InputHandler::s_wheelMutex;
float                  InputHandler::s_wheelDelta = 0.0f;
bool                   InputHandler::s_mouseDown[3] = {false, false, false};
std::atomic<bool>      InputHandler::s_pendingGrab{false};

void InputHandler::registerListeners() {
    auto& bus = ll::event::EventBus::getInstance();

    s_keyListener = bus.emplaceListener<ll::event::KeyInputEvent>([](ll::event::KeyInputEvent& event) {
        static int s_keyLogCount = 0;
        if (s_keyLogCount < 20) {
            bool grabbed = s_clientInstance && s_clientInstance->getMouseGrabbed();
            diag::log(
                "KeyInputEvent: code=0x%02X down=%d mouseGrabbed=%d client=%p",
                event.keyCode(),
                event.isDown() ? 1 : 0,
                grabbed ? 1 : 0,
                (void*)s_clientInstance
            );
            ++s_keyLogCount;
        }

        bool open    = EditorWindow::getInstance().isOpen();
        int  keyCode = event.keyCode();
        bool isDown  = event.isDown();

        if (!open) {
            // 仅在游戏捕获鼠标时响应（避开聊天栏/原版 UI）
            if (keyCode == kToggleKey) {
                bool mouseGrabbed = s_clientInstance && s_clientInstance->getMouseGrabbed();
                if (isDown && mouseGrabbed) {
                    event.cancel();
                    openEditor();
                }
            }
            return;
        }

        // 编辑器打开：拦截游戏按键
        if (isDown) event.cancel();
        if (!isDown) return;

        // 文本框聚焦时 M/Esc 让给 ImGui：
        //   M 正常输入字符（dia"m"ond）；Esc 先退出输入框（ImGui 处理），再按一次才关窗口
        if (ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput) {
            return;
        }

        if (keyCode == kToggleKey || keyCode == kEscapeKey) {
            closeEditor();
        }
    });

    s_mouseListener = bus.emplaceListener<ll::event::MouseInputEvent>([](ll::event::MouseInputEvent& event) {
        if (!EditorWindow::getInstance().isOpen()) return;
        {
            std::lock_guard<std::mutex> lock(s_wheelMutex);
            // 只记滚轮（相对量），光标位置在渲染线程直接读 Win32
            if (event.actionButtonId() == 4) {
                char buttonData = event.buttonData();
                s_wheelDelta += (buttonData > 0) ? 1.0f : ((buttonData < 0) ? -1.0f : 0.0f);
            }
        }
        event.cancel();
    });
}

void InputHandler::unregisterListeners() {
    auto& bus = ll::event::EventBus::getInstance();
    if (s_keyListener) {
        bus.removeListener<ll::event::KeyInputEvent>(s_keyListener);
        s_keyListener = nullptr;
    }
    if (s_mouseListener) {
        bus.removeListener<ll::event::MouseInputEvent>(s_mouseListener);
        s_mouseListener = nullptr;
    }
}

void InputHandler::setClientInstance(ClientInstance* ci) { s_clientInstance = ci; }

void InputHandler::feedIo() {
    ImGuiIO& io = ImGui::GetIO();

    HWND hwnd = DX11Hook::getHwnd();
    if (hwnd) {
        RECT rect;
        if (GetClientRect(hwnd, &rect)) {
            io.DisplaySize = ImVec2(
                static_cast<float>(rect.right - rect.left),
                static_cast<float>(rect.bottom - rect.top)
            );
        }
        POINT p{};
        if (GetCursorPos(&p)) {
            ScreenToClient(hwnd, &p);
            io.AddMousePosEvent(static_cast<float>(p.x), static_cast<float>(p.y));
        }
    }

    for (int i = 0; i < 3; ++i) {
        bool down = (GetAsyncKeyState(kMouseVk[i]) & 0x8000) != 0;
        if (down != s_mouseDown[i]) {
            io.AddMouseButtonEvent(i, down);
            s_mouseDown[i] = down;
        }
    }

    float wheel = 0.0f;
    {
        std::lock_guard<std::mutex> lock(s_wheelMutex);
        wheel         = s_wheelDelta;
        s_wheelDelta  = 0.0f;
    }
    if (wheel != 0.0f) {
        io.AddMouseWheelEvent(0.0f, wheel);
    }
}

void InputHandler::acquireMouseState() {
    if (s_clientInstance) s_clientInstance->releaseMouse();
    // 游戏隐藏系统光标后不会自动恢复，改用 ImGui 软件光标
    if (ImGui::GetCurrentContext()) {
        ImGui::GetIO().MouseDrawCursor = true;
    }
}

void InputHandler::restoreMouseState() {
    // 软件光标关闭（渲染线程安全）
    if (ImGui::GetCurrentContext()) {
        ImGui::GetIO().MouseDrawCursor = false;
    }
    // grabMouse 必须回游戏线程执行
    s_pendingGrab.store(true, std::memory_order_release);
}

void InputHandler::processPendingGrab() {
    if (s_pendingGrab.exchange(false, std::memory_order_acq_rel)) {
        if (s_clientInstance) s_clientInstance->grabMouse();
    }
}

void InputHandler::openEditor() {
    EditorWindow::getInstance().setOpen(true);
    {
        std::lock_guard<std::mutex> lock(s_wheelMutex);
        s_wheelDelta = 0.0f;
    }
    acquireMouseState();
}

void InputHandler::closeEditor() {
    EditorWindow::getInstance().setOpen(false);
    restoreMouseState();
}

} // namespace bedieditor
