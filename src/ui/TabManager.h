#pragma once

#include <imgui.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace bedieditor {

// 经典页签栏 + 可分离/合并窗口的页签管理（仅经典页签模式使用；胶囊导航由 EditorWindow 按 order() 自行绘制）。
//
// 交互（浏览器式）：
//   - 按住页签左右拖动 → 调整顺序（其他页签让位滑动，插入处有主题色指示条）。
//   - 把页签拖出主窗口外松开 → 该页在新窗口打开（窗口从落点淡入放大）。
//   - 独立窗口：顶部有迷你页签条；把该页签拖回主窗口（页签栏任意位置决定插入顺序，其他位置恢复原位）、
//     或把整个窗口的标题栏拖到主窗口上松开、或点窗口 X / 「合并」按钮 → 合并回主窗口（窗口收进页签的动画）。
//   - 拖动中页签以半透明"幽灵"跟随光标，并显示提示（新建窗口 / 合并回主窗口）。
//   - 动画受 Style::animNav（页签滑动、幽灵）与 Style::animPage（窗口分离/合并/淡入）控制；关闭时立即到位。
//
// 状态（顺序、独立窗口、当前页）可由调用方持久化（State / setState）。
class TabManager {
public:
    static constexpr int kMaxPages = 16;

    struct Style {
        ImVec4 accent{0.26f, 0.62f, 0.96f, 1.0f};
        bool   animNav  = true;
        bool   animPage = true;
        float  dt       = 1.0f / 60.0f;
        char const* mainWindowTitle = "BediEditor - 世界编辑器";
    };

    struct WindowState {
        int   page = 0;
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        int   pos = 0; // 合并回主窗口时的恢复位置（主窗口页签序号）
    };
    struct State {
        std::vector<int>         order;    // 主窗口页签顺序（page id）
        std::vector<WindowState> detached; // 独立窗口
        int                      active = 0; // 主窗口当前页（-1 = 无）
    };
    struct Rect {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };

    using LogFn = void (*)(char const*);
    void setLogger(LogFn fn) { mLog = fn; }

    void init(int pageCount, char const* const* names);
    int  pageCount() const { return mCount; }
    char const* pageName(int page) const;

    // ---- 状态 ----
    int  activePage() const { return mActive; }
    bool selectPage(int page); // 主窗口切换到指定页（必须在主窗口页签里）；返回是否有变化
    int  orderCount() const { return static_cast<int>(mOrder.size()); }
    int  orderAt(int i) const { return (i >= 0 && i < orderCount()) ? mOrder[static_cast<size_t>(i)] : -1; }
    bool isDetached(int page) const; // 在独立窗口里（不含正在合并动画中的页）
    State state() const;
    void  setState(State const& s); // 校验并恢复（启动时）；不合法的项会被丢弃/补齐
    void  dockAll();                // 全部合并回主窗口（切到胶囊导航 / 关闭时用）
    void  resetLayout();            // 重置页签布局：恢复默认顺序 0..N-1、全部页签收回主窗口、选中第 0 页（地图）
    void  resetTabAnim();           // 下次绘制时页签直接到位（不播放滑动）
    bool  takeDirty();              // 顺序/独立窗口/位置有变化（用于持久化）
    Rect  mainTabRect(int page) const;      // 上一次主窗口绘制后的页签矩形（屏幕坐标；用于测试/调试）
    Rect  detachedWindowRect(int page) const;
    Rect  detachedTabRect(int page) const;  // 独立窗口内迷你页签矩形（屏幕坐标）

    // ---- 绘制 ----
    // 主窗口内画经典页签栏（调用方在 InvisibleButton 之前先设置光标位置；本函数包含 InvisibleButton 与 Dummy）。
    // winMin/winMax 为主窗口矩形（用于"拖出窗口"判定）。
    void drawMainStrip(ImVec2 winMin, ImVec2 winMax, Style const& st);
    // 画独立窗口（每个 Begin/End 一个）。drawContent(page) 在窗口内、迷你页签条下方绘制页面内容。
    void drawDetachedWindows(Style const& st, std::function<void(int page)> const& drawContent);
    // 前景层：拖动幽灵 / 合并飞行窗口 / 提示文字（在全部窗口绘制完之后调用）。
    void drawOverlay(Style const& st);

private:
    struct Detached {
        bool  active   = false;
        bool  opening  = false;
        float openT    = 0.0f;
        ImVec2 openFromPos{}, openFromSize{};
        ImVec2 pos{}, size{};      // 目标/当前几何（未初始化时用默认值）
        bool  geomInit = false;
        bool  firstFrame = true;
        bool  focusPending = false;
        bool  wasMoving = false;
        bool  closing  = false;
        float closeT   = 0.0f;
        bool  closeFromWindow = false;
        ImVec2 closeFromPos{}, closeFromSize{};
        ImVec2 closeToPos{}, closeToSize{};
        int   restorePos = 0;
        float titleH = 0.0f;
        ImVec2 lastPos{}, lastSize{};
    };

    struct Drag {
        bool   active      = false; // 已按下（尚未超过拖动阈值）
        bool   dragging    = false; // 正在拖动
        bool   fromDetached = false;
        int    page        = -1;
        ImVec2 pressMouse{};
        float  grabDX      = 0.0f;
        float  x           = 0.0f;  // 幽灵左边缘（屏幕 x）
        float  width       = 0.0f;
    };

    // geometry / animation
    int  mCount = 0;
    std::vector<std::string> mNames;
    std::vector<int> mOrder;
    int  mActive = -1;
    std::array<Detached, kMaxPages> mDet{};
    bool mDirty = false;

    // 页签左缘（屏幕坐标）：主窗口整体平移时按行原点位移同步；滑动动画只负责相对布局（拖动主窗口时直接到位）
    float mTabX[kMaxPages] = {};
    float mTabW[kMaxPages] = {};
    bool  mTabInit = false;

    // last main strip geometry (screen coords)
    float  mRowX0 = 0.0f, mRowY0 = 0.0f, mRowH = 0.0f, mRowX1 = 0.0f;
    float  mTabWLast[kMaxPages] = {};
    ImVec2 mMainMin{}, mMainMax{};
    int    mMainFrame = -1;

    Drag mDrag;
    int  mDropIndex = -1;
    bool mDropOutside = false;
    bool mOverMain = false;
    bool mOverTabBar = false;
    float mDropGapX = 0.0f;
    std::array<Rect, kMaxPages> mDetTabRect{};
    std::array<Rect, kMaxPages> mDetWinRect{};

    // helpers
    void  computeWidths(float availW, float sc, float& pad, float widths[kMaxPages]) const;
    int   insertionIndex(float mouseX, int excludePage) const; // 相对 mOrder 去掉 excludePage 后的插入位置
    float gapXFor(int index, int excludePage) const;
    void  moveInOrder(int page, int index);
    void  detachPage(int page, ImVec2 mouse, Style const& st);
    void  mergeFromTab(int page, int index, float startTabX, ImVec2 fromPos, ImVec2 fromSize, bool fromWindow);
    void  mergeFromWindow(int page);
    void  startMergeAnim(int page, int index, float startTabX, ImVec2 fromPos, ImVec2 fromSize, bool fromWindow);
    Rect  slotRect(int page) const;
    Rect  rowRect() const;
    bool  mouseInMain(ImVec2 m) const;
    bool  mouseInRow(ImVec2 m) const;
    void  hitTestTab(ImVec2 mouse, int& outPage) const;
    void  drawTabShape(ImDrawList* dl, Rect r, char const* label, bool active, bool hover, ImVec4 const& accent, float fontSz) const;
    void  drawGhostTab(ImDrawList* dl, float x, float yCenter, float w, float h, int page, float alpha, ImVec4 const& accent) const;
    void  drawHint(ImDrawList* dl, float x, float y, char const* text) const;
    void  resetDrag();

    LogFn mLog = nullptr;
    void  logf(char const* fmt, ...);
    int   mDbgWaitFrames = 0;
};

} // namespace bedieditor
