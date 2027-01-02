#include "helper/DX11Hook.h"

#include "diag/Log.h"
#include "helper/InputHandler.h"
#include "ui/EditorWindow.h"
#include "ui/GameAssets.h"
#include "ui/UiTheme.h"
#include "world/WorldData.h"

#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>
#include <imgui.h>
#include <imgui_internal.h> // GImGui / HoveredWindow：窗口缩放光标检测


#include <ll/api/memory/Hook.h>

#include <atomic>
#include <chrono>
#include <imm.h>

#pragma comment(lib, "imm32.lib")

// imgui 上游在 #if 0 中隐藏此声明，需自行前置声明
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace bedieditor::DX11Hook {

namespace {

using Present_t             = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
using Present1_t            = HRESULT(__stdcall*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffers_t       = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ExecuteCommandLists_t = void(__stdcall*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

Present_t             oPresent             = nullptr;
Present1_t            oPresent1            = nullptr;
ResizeBuffers_t       oResizeBuffers       = nullptr;
ExecuteCommandLists_t oExecuteCommandLists = nullptr;

ll::memory::FuncPtr g_targetPresent             = nullptr;
ll::memory::FuncPtr g_detourPresent             = nullptr;
ll::memory::FuncPtr g_targetPresent1            = nullptr;
ll::memory::FuncPtr g_detourPresent1            = nullptr;
ll::memory::FuncPtr g_targetResizeBuffers       = nullptr;
ll::memory::FuncPtr g_detourResizeBuffers       = nullptr;
ll::memory::FuncPtr g_targetExecuteCommandLists = nullptr;
ll::memory::FuncPtr g_detourExecuteCommandLists = nullptr;

ID3D11Device*        g_pd3d11Device        = nullptr;
ID3D11DeviceContext* g_pd3d11DeviceContext = nullptr;

// D3D12 模式：游戏用 D3D12，我们用 D3D11On12 桥接渲染 ImGui
ID3D11On12Device*   g_d3d11On12Device   = nullptr;
ID3D12CommandQueue* g_pGameCommandQueue = nullptr;

HWND              g_hWnd = nullptr;
std::atomic<bool> g_initialized{false};
GraphicsAPI       g_currentAPI = GraphicsAPI::Unknown;
bool              g_win32Inited = false;

std::atomic<bool> g_shuttingDown{false};
std::atomic<int>  g_renderInFlight{0};

// 编辑器打开期间临时解除 IME 关联（ImGui 不支持 IME，中文输入法会吞掉字母键）
HIMC g_savedIme    = nullptr;
bool g_imeDisabled = false;

void restoreImeIfDisabled() {
    if (g_imeDisabled && g_hWnd) {
        ImmAssociateContext(g_hWnd, g_savedIme);
        diag::log("IME: restored");
    }
    g_imeDisabled = false;
    g_savedIme    = nullptr;
}

// 窗口过程子类化：编辑器打开时让系统光标可见
WNDPROC g_origWndProc = nullptr;

LRESULT CALLBACK wndProcHook(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (!g_shuttingDown.load(std::memory_order_acquire)) {
        bool editorOpen = EditorWindow::getInstance().isOpen();

        // 编辑器打开时把键盘/字符消息转发给 ImGui（文本输入、中文输入法）。
        // 不消费消息：游戏侧的 KeyInputEvent 仍需触发（M/Esc 开关窗口依赖它）。
        if (editorOpen && ImGui::GetCurrentContext()) {
            switch (msg) {
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
            case WM_KEYUP:
            case WM_SYSKEYUP:
            case WM_CHAR:
            case WM_SYSCHAR:
            case WM_SETFOCUS:
            case WM_KILLFOCUS: {
                static int s_keyLog = 0;
                if (msg == WM_KEYDOWN && s_keyLog < 12) {
                    ++s_keyLog;
                    diag::log("wndProc: WM_KEYDOWN vk=0x%02X", (unsigned)wParam);
                }
                ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
                break;
            }
            default:
                break;
            }
        }

        if (editorOpen && msg == WM_SETCURSOR) {
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
    }
    if (g_origWndProc) return CallWindowProcW(g_origWndProc, hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void installWndProcHook() {
    if (g_hWnd && !g_origWndProc) {
        g_origWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&wndProcHook))
        );
    }
}

void removeWndProcHook() {
    if (g_hWnd && g_origWndProc) {
        // 仅当链顶仍是我们的 hook 时才还原，避免摘掉其他模组后续挂的钩子
        if (GetWindowLongPtrW(g_hWnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&wndProcHook)) {
            SetWindowLongPtrW(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
            g_origWndProc = nullptr;
        }
    }
}

void shutdownImGui() {
    if (g_initialized) {
        assets::releaseAll();
        if (g_win32Inited) {
            ImGui_ImplWin32_Shutdown();
            g_win32Inited = false;
        }
        ImGui_ImplDX11_Shutdown();
        ImGui::DestroyContext();
        g_initialized = false;
        g_currentAPI  = GraphicsAPI::Unknown;
    }
}

void cleanupD3D11On12() {
    if (g_d3d11On12Device) {
        g_d3d11On12Device->Release();
        g_d3d11On12Device = nullptr;
    }
    if (g_pGameCommandQueue) {
        g_pGameCommandQueue->Release();
        g_pGameCommandQueue = nullptr;
    }
}

void __stdcall hkExecuteCommandLists(
    ID3D12CommandQueue*       pQueue,
    UINT                      NumCommandLists,
    ID3D12CommandList* const* ppCommandLists
) {
    if (!g_pGameCommandQueue) {
        D3D12_COMMAND_QUEUE_DESC desc = pQueue->GetDesc();
        if (desc.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            g_pGameCommandQueue = pQueue;
            g_pGameCommandQueue->AddRef();
        }
    }
    oExecuteCommandLists(pQueue, NumCommandLists, ppCommandLists);
}

HRESULT __stdcall hkResizeBuffers(
    IDXGISwapChain* pSwapChain,
    UINT            BufferCount,
    UINT            Width,
    UINT            Height,
    DXGI_FORMAT     NewFormat,
    UINT            SwapChainFlags
) {
    // 分辨率/窗口变化：先销毁 ImGui，下帧在 Present 里重建
    if (g_initialized) {
        ImGui_ImplDX11_Shutdown();
        ImGui::DestroyContext();
        g_initialized = false;
        g_currentAPI  = GraphicsAPI::Unknown;
    }
    return oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
}

bool initGraphics(IDXGISwapChain* pSwapChain) {
    if (g_initialized) return true;
    diag::log("DX11Hook::initGraphics: probing swapchain device");

    // 优先 D3D11
    HRESULT hr11 = pSwapChain->GetDevice(__uuidof(ID3D11Device), (void**)&g_pd3d11Device);
    if (SUCCEEDED(hr11)) {
        g_currentAPI = GraphicsAPI::D3D11;
        g_pd3d11Device->GetImmediateContext(&g_pd3d11DeviceContext);
        diag::log("DX11Hook::initGraphics: D3D11 device ok");
    } else {
        // D3D12 模式：D3D11On12
        if (!g_pGameCommandQueue) return false;

        ID3D12Device* pD3D12Device = nullptr;
        if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D12Device), (void**)&pD3D12Device))) {
            if (SUCCEEDED(D3D11On12CreateDevice(
                    pD3D12Device,
                    D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                    nullptr,
                    0,
                    (IUnknown**)&g_pGameCommandQueue,
                    1,
                    0,
                    &g_pd3d11Device,
                    &g_pd3d11DeviceContext,
                    nullptr
                ))) {
                g_pd3d11Device->QueryInterface(__uuidof(ID3D11On12Device), (void**)&g_d3d11On12Device);
                g_currentAPI = GraphicsAPI::D3D12;
            }
            pD3D12Device->Release();
        }
    }

    if (g_pd3d11Device) {
        DXGI_SWAP_CHAIN_DESC sd;
        pSwapChain->GetDesc(&sd);
        g_hWnd = sd.OutputWindow;
        if (!g_hWnd) g_hWnd = FindWindowW(L"Minecraft", NULL);
        diag::log("DX11Hook::initGraphics: hwnd=%p", (void*)g_hWnd);
        installWndProcHook();

        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        // 光标显隐由本模组自己管理（软件光标），避免 win32 后端每个平台帧改系统光标
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        // 不写 imgui.ini（窗口/设置由本模组管理；界面设置保存到 mods/BediEditor/ui.json）
        io.IniFilename = nullptr;
        // 中文字体：微软雅黑；字号取自界面设置（默认 18 px）
        int const fontPx = UiTheme::getInstance().desiredFontSize();
        io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\msyh.ttc", static_cast<float>(fontPx), NULL, io.Fonts->GetGlyphRangesChineseFull());
        UiTheme::getInstance().noteBuiltFontSize(fontPx);

        ImGui_ImplDX11_Init(g_pd3d11Device, g_pd3d11DeviceContext);
        // 平台后端：键盘/文本输入依赖 WndProcHandler 的后端数据（bd），必须初始化
        bool win32Inited = ImGui_ImplWin32_Init(g_hWnd);
        diag::log("DX11Hook::initGraphics: ImGui_ImplWin32_Init -> %s", win32Inited ? "true" : "false");
        g_win32Inited = win32Inited;
        g_initialized = true;
        diag::log("DX11Hook::initGraphics: ImGui initialized (API=%d)", (int)g_currentAPI);
        return true;
    }

    diag::log("DX11Hook::initGraphics: FAILED to obtain any D3D11 device");
    return false;
}

void renderImGuiFrame(ID3D11RenderTargetView* rtv) {
    g_pd3d11DeviceContext->OMSetRenderTargets(1, &rtv, NULL);

    // 编辑器打开期间每帧解除光标钳制（游戏抓鼠标时会每帧把光标钳回屏幕中心）
    bool const editorOpen = EditorWindow::getInstance().isOpen();
    if (editorOpen) {
        ClipCursor(nullptr);
    }

    ImGuiIO& io = ImGui::GetIO();

    if (g_hWnd) {
        RECT rect;
        if (GetClientRect(g_hWnd, &rect)) {
            io.DisplaySize =
                ImVec2(static_cast<float>(rect.right - rect.left), static_cast<float>(rect.bottom - rect.top));
        }
    }

    static auto s_lastFrameTime = std::chrono::steady_clock::now();
    auto        now             = std::chrono::steady_clock::now();
    float       dt              = std::chrono::duration<float>(now - s_lastFrameTime).count();
    s_lastFrameTime             = now;
    io.DeltaTime                = dt > 0.0f ? dt : 1.0f / 60.0f;

    // 输入必须在 NewFrame 前喂入，本帧生效
    InputHandler::feedIo();

    // 界面主题：应用样式配色/背景不透明度、处理字号重建与延迟保存（必须在 NewFrame 前）
    UiTheme::getInstance().prepareFrame();

    if (g_win32Inited) {
        ImGui_ImplWin32_NewFrame();
    }
    ImGui_ImplDX11_NewFrame();
    // 默认鼠标光标（ImGui 软件光标：箭头 / 文本 I 型 / 窗口缩放）大小（50%–200%）；地图选区光标由 MapView 自绘并单独缩放
    ImGui::GetStyle().MouseCursorScale = std::clamp(
        UiTheme::getInstance().settings().defaultCursorScale,
        UiTheme::kMinDefaultCursorScale,
        UiTheme::kMaxDefaultCursorScale
    );
    ImGui::NewFrame();
    if (EditorWindow::getInstance().isOpen()) {
        assets::frameReset();
        assets::probe();
    }

    EditorWindow::getInstance().draw();

    // 窗口缩放光标：编辑器使用 ImGui 软件光标，且设置了 NoMouseCursorChange，ImGui 不会自动设置
    // 缩放光标形状；这里在鼠标悬停可缩放窗口的边缘时手动 SetMouseCursor（箭头/文本输入等由控件自行设置）。
    if (EditorWindow::getInstance().isOpen()) {
        ImGuiContext& g = *GImGui;
        if (g.MouseCursor == ImGuiMouseCursor_Arrow && g.OpenPopupStack.Size == 0) {
            ImVec2 const m = g.IO.MousePos;
            // HoveredWindow 可能是覆盖窗口边缘的子窗口；从后往前找鼠标所在的最上层可缩放根窗口
            ImGuiWindow* w = nullptr;
            for (int i = g.Windows.Size - 1; i >= 0; --i) {
                ImGuiWindow* cw = g.Windows[i];
                if (!cw || !cw->Active) continue;
                if (cw->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMouseInputs)) continue;
                ImVec2 const cmx(cw->Pos.x + cw->Size.x, cw->Pos.y + cw->Size.y);
                if (m.x < cw->Pos.x || m.x > cmx.x || m.y < cw->Pos.y || m.y > cmx.y) continue;
                w = cw;
                break;
            }
            if (w) {
                ImVec2 const mn = w->Pos;
                ImVec2 const mx(mn.x + w->Size.x, mn.y + w->Size.y);
                float const  b  = 9.0f;
                bool const   left   = m.x >= mn.x && m.x <= mn.x + b;
                bool const   right  = m.x >= mx.x - b && m.x <= mx.x;
                bool const   top    = m.y >= mn.y && m.y <= mn.y + b;
                bool const   bottom = m.y >= mx.y - b && m.y <= mx.y;
                if ((left || right) && (top || bottom)) {
                    ImGui::SetMouseCursor(((left && top) || (right && bottom)) ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);
                } else if (top || bottom) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
                } else if (left || right) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                }
            }
        }
    }

    // 自诊断指示器：窗口关闭时左上角画一个绿色小方块，证明渲染管线在工作
    if (!EditorWindow::getInstance().isOpen() && world().inWorld) {
        ImGui::GetBackgroundDrawList()->AddRectFilled(
            ImVec2(4.0f, 4.0f),
            ImVec2(14.0f, 14.0f),
            IM_COL32(0, 220, 120, 140)
        );
    }

    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    ID3D11RenderTargetView* nullRTV = nullptr;
    g_pd3d11DeviceContext->OMSetRenderTargets(1, &nullRTV, NULL);
    rtv->Release();
}

void RenderImGui(IDXGISwapChain* pSwapChain) {
    static bool s_firstLogged = false;
    if (!s_firstLogged) {
        s_firstLogged = true;
        diag::log("DX11Hook: Present hook fired (first frame)");
    }
    if (g_shuttingDown.load(std::memory_order_acquire)) return;

    g_renderInFlight.fetch_add(1, std::memory_order_acq_rel);
    struct InFlightGuard {
        ~InFlightGuard() { g_renderInFlight.fetch_sub(1, std::memory_order_acq_rel); }
    } guard;
    if (g_shuttingDown.load(std::memory_order_acquire)) return;

    if (!g_initialized) {
        if (!initGraphics(pSwapChain)) return;
    }

    if (g_d3d11On12Device) {
        // D3D12 模式
        UINT             bufferIndex = 0;
        IDXGISwapChain3* pSwapChain3 = nullptr;
        if (SUCCEEDED(pSwapChain->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&pSwapChain3))) {
            bufferIndex = pSwapChain3->GetCurrentBackBufferIndex();
            pSwapChain3->Release();
        }

        ID3D12Resource* d3d12BackBuffer = nullptr;
        if (SUCCEEDED(pSwapChain->GetBuffer(bufferIndex, __uuidof(ID3D12Resource), (void**)&d3d12BackBuffer))) {
            ID3D11Resource*      wrappedBackBuffer = nullptr;
            D3D11_RESOURCE_FLAGS d3d11Flags        = {D3D11_BIND_RENDER_TARGET};

            if (SUCCEEDED(g_d3d11On12Device->CreateWrappedResource(
                    d3d12BackBuffer,
                    &d3d11Flags,
                    D3D12_RESOURCE_STATE_PRESENT,
                    D3D12_RESOURCE_STATE_PRESENT,
                    __uuidof(ID3D11Resource),
                    (void**)&wrappedBackBuffer
                ))) {
                ID3D11RenderTargetView* rtv = nullptr;
                g_pd3d11Device->CreateRenderTargetView(wrappedBackBuffer, NULL, &rtv);

                g_d3d11On12Device->AcquireWrappedResources(&wrappedBackBuffer, 1);

                if (rtv) renderImGuiFrame(rtv);

                g_d3d11On12Device->ReleaseWrappedResources(&wrappedBackBuffer, 1);
                wrappedBackBuffer->Release();

                g_pd3d11DeviceContext->ClearState();
                g_pd3d11DeviceContext->Flush();
            }
            d3d12BackBuffer->Release();
        }
    } else {
        // D3D11 模式
        ID3D11Texture2D* pBackBuffer = nullptr;
        if (SUCCEEDED(pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&pBackBuffer))) {
            ID3D11RenderTargetView* rtv = nullptr;
            g_pd3d11Device->CreateRenderTargetView(pBackBuffer, NULL, &rtv);
            pBackBuffer->Release();

            if (rtv) {
                renderImGuiFrame(rtv);
                g_pd3d11DeviceContext->ClearState();
                g_pd3d11DeviceContext->Flush();
            }
        }
    }
}

HRESULT __stdcall hkPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    RenderImGui(pSwapChain);
    return oPresent(pSwapChain, SyncInterval, Flags);
}

HRESULT __stdcall hkPresent1(
    IDXGISwapChain1*               pSwapChain,
    UINT                           SyncInterval,
    UINT                           Flags,
    const DXGI_PRESENT_PARAMETERS* pParams
) {
    RenderImGui(pSwapChain);
    return oPresent1(pSwapChain, SyncInterval, Flags, pParams);
}

} // namespace

bool init() {
    g_shuttingDown.store(false, std::memory_order_release);

    HWND hwnd = FindWindowW(L"Minecraft", NULL);
    if (!hwnd) hwnd = GetForegroundWindow();
    if (!hwnd) {
        diag::log("DX11Hook::init: no window found");
        return false;
    }
    diag::log("DX11Hook::init: hwnd=%p", (void*)hwnd);

    // 建一个 dummy swapchain 拿虚表，安装进程级钩子
    D3D_FEATURE_LEVEL    featureLevel = D3D_FEATURE_LEVEL_11_0;
    DXGI_SWAP_CHAIN_DESC sd           = {};
    sd.BufferCount                    = 1;
    sd.BufferDesc.Format              = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage                    = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow                   = hwnd;
    sd.SampleDesc.Count               = 1;
    sd.Windowed                       = TRUE;
    sd.SwapEffect                     = DXGI_SWAP_EFFECT_DISCARD;

    ID3D11Device*        dummyDevice    = nullptr;
    IDXGISwapChain*      dummySwapChain = nullptr;
    ID3D11DeviceContext* dummyContext   = nullptr;

    if (!SUCCEEDED(D3D11CreateDeviceAndSwapChain(
            NULL,
            D3D_DRIVER_TYPE_HARDWARE,
            NULL,
            0,
            &featureLevel,
            1,
            D3D11_SDK_VERSION,
            &sd,
            &dummySwapChain,
            &dummyDevice,
            NULL,
            &dummyContext
        ))) {
        return false;
    }

    void** pVTable = *reinterpret_cast<void***>(dummySwapChain);

    // Hook Present (vtable[8])
    Present_t presentPtr = reinterpret_cast<Present_t>(pVTable[8]);
    g_targetPresent      = ll::memory::toFuncPtr(presentPtr);
    g_detourPresent      = ll::memory::toFuncPtr(&hkPresent);
    ll::memory::hook(
        g_targetPresent,
        g_detourPresent,
        reinterpret_cast<ll::memory::FuncPtr*>(&oPresent),
        ll::memory::HookPriority::Normal
    );

    // Hook ResizeBuffers (vtable[13])
    ResizeBuffers_t resizeBuffersPtr = reinterpret_cast<ResizeBuffers_t>(pVTable[13]);
    g_targetResizeBuffers            = ll::memory::toFuncPtr(resizeBuffersPtr);
    g_detourResizeBuffers            = ll::memory::toFuncPtr(&hkResizeBuffers);
    ll::memory::hook(
        g_targetResizeBuffers,
        g_detourResizeBuffers,
        reinterpret_cast<ll::memory::FuncPtr*>(&oResizeBuffers),
        ll::memory::HookPriority::Normal
    );

    // Hook Present1 (vtable[22]) if available
    IDXGISwapChain1* dummySwapChain1 = nullptr;
    if (SUCCEEDED(dummySwapChain->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&dummySwapChain1))) {
        void**     pVTable1    = *reinterpret_cast<void***>(dummySwapChain1);
        Present1_t present1Ptr = reinterpret_cast<Present1_t>(pVTable1[22]);
        g_targetPresent1       = ll::memory::toFuncPtr(present1Ptr);
        g_detourPresent1       = ll::memory::toFuncPtr(&hkPresent1);
        ll::memory::hook(
            g_targetPresent1,
            g_detourPresent1,
            reinterpret_cast<ll::memory::FuncPtr*>(&oPresent1),
            ll::memory::HookPriority::Normal
        );
        dummySwapChain1->Release();
    }

    dummySwapChain->Release();
    dummyDevice->Release();
    dummyContext->Release();

    // Hook D3D12 CommandQueue::ExecuteCommandLists（D3D12 模式探测）
    ID3D12Device* pDummyD12Device = nullptr;
    if (SUCCEEDED(
            D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&pDummyD12Device)
        )) {
        D3D12_COMMAND_QUEUE_DESC queueDesc = {};
        queueDesc.Type                     = D3D12_COMMAND_LIST_TYPE_DIRECT;
        ID3D12CommandQueue* pDummyQueue    = nullptr;
        if (SUCCEEDED(
                pDummyD12Device->CreateCommandQueue(&queueDesc, __uuidof(ID3D12CommandQueue), (void**)&pDummyQueue)
            )) {
            void** pVTable12 = *reinterpret_cast<void***>(pDummyQueue);
            // vtable[10] = ExecuteCommandLists
            ExecuteCommandLists_t executeCommandListsPtr = reinterpret_cast<ExecuteCommandLists_t>(pVTable12[10]);
            g_targetExecuteCommandLists                  = ll::memory::toFuncPtr(executeCommandListsPtr);
            g_detourExecuteCommandLists                  = ll::memory::toFuncPtr(&hkExecuteCommandLists);
            ll::memory::hook(
                g_targetExecuteCommandLists,
                g_detourExecuteCommandLists,
                reinterpret_cast<ll::memory::FuncPtr*>(&oExecuteCommandLists),
                ll::memory::HookPriority::Normal
            );
            pDummyQueue->Release();
        }
        pDummyD12Device->Release();
    }

    return true;
}

void shutdown() {
    g_shuttingDown.store(true, std::memory_order_release);
    // 等 in-flight 帧退出（最多 2s）
    for (int i = 0; i < 200 && g_renderInFlight.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(10);
    }

    if (g_targetPresent && g_detourPresent) {
        ll::memory::unhook(g_targetPresent, g_detourPresent);
    }
    if (g_targetPresent1 && g_detourPresent1) {
        ll::memory::unhook(g_targetPresent1, g_detourPresent1);
    }
    if (g_targetResizeBuffers && g_detourResizeBuffers) {
        ll::memory::unhook(g_targetResizeBuffers, g_detourResizeBuffers);
    }
    if (g_targetExecuteCommandLists && g_detourExecuteCommandLists) {
        ll::memory::unhook(g_targetExecuteCommandLists, g_detourExecuteCommandLists);
    }
    shutdownImGui();
    restoreImeIfDisabled();
    removeWndProcHook();
    if (g_pd3d11DeviceContext) {
        g_pd3d11DeviceContext->Release();
        g_pd3d11DeviceContext = nullptr;
    }
    if (g_pd3d11Device) {
        g_pd3d11Device->Release();
        g_pd3d11Device = nullptr;
    }
    cleanupD3D11On12();
    g_hWnd = nullptr;
}

GraphicsAPI getCurrentAPI() { return g_currentAPI; }

// 由游戏主线程（ClientInstance::update 钩子）每帧调用：
// 编辑器打开时解除窗口的 IME 关联（ImGui 不支持 IME，中文输入法会吞掉字母键）；
// 必须在窗口所属线程（游戏主线程）调用 Imm*，在渲染线程调用会死锁。
void syncImeWithEditor() {
    if (!g_hWnd) return;
    bool editorOpen = EditorWindow::getInstance().isOpen();
    if (editorOpen == g_imeDisabled) return;
    if (editorOpen) {
        diag::log("IME: disabling while editor open");
        g_savedIme    = ImmAssociateContext(g_hWnd, nullptr);
        g_imeDisabled = true;
        diag::log("IME: disabled while editor open (prev=%p)", (void*)g_savedIme);
    } else {
        diag::log("IME: restoring");
        restoreImeIfDisabled();
    }
}

ID3D11Device* getDevice() { return g_pd3d11Device; }

ID3D11DeviceContext* getContext() { return g_pd3d11DeviceContext; }

HWND getHwnd() { return g_hWnd; }

} // namespace bedieditor::DX11Hook
