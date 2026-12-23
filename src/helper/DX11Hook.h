#pragma once

#include <windows.h>

// 避免与 LeviLamina 头文件中的 D3D12 定义冲突
#define D3D12_FEATURE_DATA_D3D12_OPTIONS  D3D12_FEATURE_DATA_D3D12_OPTIONS_LEGACY
#define D3D12_FEATURE_DATA_ARCHITECTURE  D3D12_FEATURE_DATA_ARCHITECTURE_LEGACY
#define D3D12_RAYTRACING_GEOMETRY_DESC  D3D12_RAYTRACING_GEOMETRY_DESC_LEGACY

#include <d3d11.h>
#include <d3d11on12.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#undef D3D12_FEATURE_DATA_D3D12_OPTIONS
#undef D3D12_FEATURE_DATA_ARCHITECTURE
#undef D3D12_RAYTRACING_GEOMETRY_DESC

// windows.h 会把 rpcndr.h 的 small/middle/large 宏带进来，破坏 LeviLamina 头文件
#undef small
#undef middle
#undef large

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

namespace bedieditor::DX11Hook {

enum class GraphicsAPI {
    Unknown,
    D3D11,
    D3D12
};

// 安装/卸载 Present 等钩子（在渲染线程调用一次）
bool init();
void shutdown();

GraphicsAPI getCurrentAPI();

// 游戏使用的 D3D11 设备（D3D12 模式为 D3D11On12 设备）
ID3D11Device*        getDevice();
ID3D11DeviceContext* getContext();

// 游戏主窗口句柄
HWND getHwnd();

// 按编辑器开关状态同步输入法（必须在游戏主线程调用；渲染线程调用 Imm* 会死锁）
void syncImeWithEditor();

} // namespace bedieditor::DX11Hook
