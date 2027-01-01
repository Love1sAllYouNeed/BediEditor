#include "helper/InputHandler.h"

#include "diag/Log.h"
#include "helper/DX11Hook.h"
#include "ui/EditorWindow.h"
#include "ui/UiTheme.h"
#include "world/WorldData.h"

#include <ll/api/event/EventBus.h>
#include <ll/api/event/input/KeyInputEvent.h>
#include <ll/api/event/input/MouseInputEvent.h>

#include <imgui.h>

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace bedieditor {

namespace {
constexpr int kDefaultToggleKey = 0x4D; // 'M'（可在设置页更改，保存于 ui.json 的 editorKey）
constexpr int kEscapeKey        = 0x1B; // VK_ESCAPE（固定用于关闭编辑器 / 取消捕获）
constexpr int kMouseVk[3]       = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON};

std::atomic<bool> s_capturingKey{false};
std::atomic<int>  s_capturedKey{0};

bool isModifierKey(int vk) {
    switch (vk) {
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
    case VK_CAPITAL:
    case VK_NUMLOCK:
    case VK_SCROLL:
        return true;
    default:
        return false;
    }
}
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
        bool closing = EditorWindow::getInstance().isClosing();
        int  keyCode = event.keyCode();
        bool isDown  = event.isDown();

        // 设置页「更改快捷键」捕获中：吞掉下一次按键（Esc 取消；修饰键忽略；其余键作为新快捷键）
        if (s_capturingKey.load(std::memory_order_relaxed)) {
            if (isDown) {
                event.cancel();
                if (keyCode == kEscapeKey) {
                    s_capturingKey.store(false, std::memory_order_relaxed);
                    s_capturedKey.store(0, std::memory_order_relaxed);
                } else if (!isModifierKey(keyCode)) {
                    s_capturedKey.store(keyCode, std::memory_order_relaxed);
                    s_capturingKey.store(false, std::memory_order_relaxed);
                    diag::log("Input: captured editor hotkey 0x%02X", keyCode);
                }
            } else {
                event.cancel();
            }
            return;
        }

        // 打开/关闭编辑器的快捷键：默认 M，可在设置页更改（ui.json editorKey）；Esc 固定可关闭
        int toggleKey = UiTheme::getInstance().settings().editorKey;
        if (toggleKey <= 0 || toggleKey >= 0xFF || toggleKey == kEscapeKey) {
            toggleKey = kDefaultToggleKey;
        }

        // 关闭淡出中（isOpen() 仍为 true）：Esc 忽略（等待淡出结束，不会重开淡出）；
        // 再按打开/关闭快捷键 = 取消关闭、保持打开（不重置地图视图）。淡出期间仍屏蔽游戏按键。
        if (open && closing) {
            if (isDown) {
                event.cancel();
                if (keyCode == toggleKey) {
                    EditorWindow::getInstance().setOpen(true); // 取消关闭淡出（setOpen 保留当前视图）
                    std::lock_guard<std::mutex> lock(s_wheelMutex);
                    s_wheelDelta = 0.0f;
                }
            }
            return;
        }

        if (!open) {
            // 仅在游戏捕获鼠标时响应（避开聊天栏/原版 UI）
            if (keyCode == toggleKey) {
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

        // 文本框聚焦时快捷键 / Esc 让给 ImGui：
        //   比如默认 M 正常输入字符（dia"m"ond）；Esc 先退出输入框（ImGui 处理），再按一次才关窗口
        if (ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput) {
            return;
        }

        if (keyCode == toggleKey || keyCode == kEscapeKey) {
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

void InputHandler::beginKeyCapture() {
    s_capturedKey.store(0, std::memory_order_relaxed);
    s_capturingKey.store(true, std::memory_order_relaxed);
}
void InputHandler::cancelKeyCapture() {
    s_capturingKey.store(false, std::memory_order_relaxed);
    s_capturedKey.store(0, std::memory_order_relaxed);
}
bool InputHandler::isCapturingKey() { return s_capturingKey.load(std::memory_order_relaxed); }
int  InputHandler::takeCapturedKey() { return s_capturedKey.exchange(0, std::memory_order_relaxed); }

std::string InputHandler::keyDisplayName(int vk) {
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num" + std::to_string(vk - VK_NUMPAD0);
    switch (vk) {
    case VK_SPACE: return "空格";
    case VK_TAB: return "Tab";
    case VK_RETURN: return "Enter";
    case VK_BACK: return "Backspace";
    case VK_INSERT: return "Insert";
    case VK_DELETE: return "Delete";
    case VK_HOME: return "Home";
    case VK_END: return "End";
    case VK_PRIOR: return "PageUp";
    case VK_NEXT: return "PageDown";
    case VK_LEFT: return "←";
    case VK_UP: return "↑";
    case VK_RIGHT: return "→";
    case VK_DOWN: return "↓";
    case VK_OEM_MINUS: return "-";
    case VK_OEM_PLUS: return "=";
    case VK_OEM_4: return "[";
    case VK_OEM_6: return "]";
    case VK_OEM_5: return "\\";
    case VK_OEM_1: return ";";
    case VK_OEM_7: return "'";
    case VK_OEM_COMMA: return ",";
    case VK_OEM_PERIOD: return ".";
    case VK_OEM_2: return "/";
    case VK_OEM_3: return "`";
    case VK_MULTIPLY: return "Num*";
    case VK_ADD: return "Num+";
    case VK_SUBTRACT: return "Num-";
    case VK_DIVIDE: return "Num/";
    case VK_DECIMAL: return "Num.";
    default: break;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "按键 0x%02X", vk);
    return buf;
}

void InputHandler::unregisterListeners() {
    s_capturingKey.store(false, std::memory_order_relaxed);
    s_capturedKey.store(0, std::memory_order_relaxed);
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
    // 关闭淡出期间不接受滚轮：避免页面内容 / 列表 / NBT 树 / 地图缩放等在淡出中响应
    if (EditorWindow::getInstance().isClosing()) wheel = 0.0f;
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
    s_capturingKey.store(false, std::memory_order_relaxed);
    EditorWindow& editor   = EditorWindow::getInstance();
    bool const    wasOpen  = editor.isOpen();
    editor.setOpen(false);
    // 关闭淡出中：鼠标状态延后到淡出结束由 EditorWindow::finalizeClose 恢复；
    // 立即关闭（动画关闭）时 setOpen 已通过 finalizeClose 恢复；已关闭时保持原有恢复行为（幂等）。
    if (!wasOpen) restoreMouseState();
}

} // namespace bedieditor
