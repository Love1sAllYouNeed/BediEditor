#include "ui/TabManager.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstdarg>
#include <cstdio>

namespace bedieditor {

namespace {

constexpr float       kDetachAnim = 0.20f; // 独立窗口出现动画时长
constexpr float       kMergeAnim  = 0.22f; // 合并回页签动画时长
constexpr float       kTabAnimK   = 18.0f; // 页签滑动速度
constexpr float       kDragSlop   = 5.0f;  // 超过该像素才算拖动

float easeOutCubic(float t) { return 1.0f - std::pow(1.0f - t, 3.0f); }
float easeInOutCubic(float t) { return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f; }

ImVec2 lerpV(ImVec2 a, ImVec2 b, float t) { return ImVec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t); }

ImVec4 withA(ImVec4 c, float a) {
    c.w *= a;
    return c;
}

ImVec2 defaultDetachedSize(int page) {
    switch (page) {
    case 0: return ImVec2(820.0f, 600.0f); // 地图
    case 1: return ImVec2(600.0f, 640.0f); // 方块信息
    case 2: return ImVec2(600.0f, 640.0f); // 实体
    case 3: return ImVec2(520.0f, 560.0f); // 玩家
    case 4: return ImVec2(640.0f, 640.0f); // 结构
    case 5: return ImVec2(600.0f, 640.0f); // 区块
    case 6: return ImVec2(680.0f, 680.0f); // 群系
    case 7: return ImVec2(660.0f, 720.0f); // 设置
    case 8: return ImVec2(700.0f, 620.0f); // 关于
    default: return ImVec2(600.0f, 600.0f);
    }
}

ImVec2 defaultDetachedPos(int page, ImVec2 size) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 const   vpPos  = vp ? vp->Pos : ImVec2(0, 0);
    ImVec2 const   vpSize = vp ? vp->Size : ImVec2(1280, 800);
    float const    x = vpPos.x + std::max(12.0f, (vpSize.x - size.x) * 0.5f) + static_cast<float>(page % 3) * 28.0f;
    float const    y = vpPos.y + std::max(12.0f, (vpSize.y - size.y) * 0.5f) + static_cast<float>(page % 3) * 22.0f;
    return ImVec2(std::clamp(x, vpPos.x + 6.0f, vpPos.x + std::max(6.0f, vpSize.x - size.x - 6.0f)),
                  std::clamp(y, vpPos.y + 6.0f, vpPos.y + std::max(6.0f, vpSize.y - size.y - 6.0f)));
}

bool containsPage(std::vector<int> const& v, int page) { return std::find(v.begin(), v.end(), page) != v.end(); }

} // namespace

// ---------------------------------------------------------------------------
// 基础
// ---------------------------------------------------------------------------

void TabManager::logf(char const* fmt, ...) {
    if (!mLog) return;
    char    buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    mLog(buf);
}

void TabManager::init(int pageCount, char const* const* names) {
    mCount = std::clamp(pageCount, 0, kMaxPages);
    mNames.clear();
    mNames.reserve(static_cast<size_t>(mCount));
    for (int i = 0; i < mCount; ++i) mNames.emplace_back(names && names[i] ? names[i] : "");
    mOrder.clear();
    for (int i = 0; i < mCount; ++i) mOrder.push_back(i);
    mActive = mCount > 0 ? 0 : -1;
    for (auto& d : mDet) d = Detached{};
    mTabInit = false;
    mDirty    = false;
    mRowH     = 0.0f;
    mMainFrame = -1;
    resetDrag();
}

char const* TabManager::pageName(int page) const {
    return (page >= 0 && page < mCount) ? mNames[static_cast<size_t>(page)].c_str() : "";
}

bool TabManager::selectPage(int page) {
    if (page < 0 || page >= mCount) return false;
    if (!containsPage(mOrder, page)) return false;
    if (mActive == page) return false;
    mActive = page;
    mDirty  = true;
    return true;
}

bool TabManager::isDetached(int page) const {
    if (page < 0 || page >= kMaxPages) return false;
    return mDet[page].active && !mDet[page].closing;
}

TabManager::State TabManager::state() const {
    State s;
    s.order = mOrder;
    for (int p = 0; p < mCount; ++p) {
        auto const& d = mDet[p];
        if (!d.active || d.closing) continue;
        WindowState w;
        w.page = p;
        w.x    = d.pos.x;
        w.y    = d.pos.y;
        w.w    = d.size.x;
        w.h    = d.size.y;
        w.pos  = d.restorePos;
        s.detached.push_back(w);
    }
    s.active = mActive;
    return s;
}

void TabManager::setState(State const& s) {
    mOrder.clear();
    for (auto& d : mDet) d = Detached{};
    mTabInit = false;
    resetDrag();

    std::vector<bool> used(static_cast<size_t>(mCount), false);
    auto validPage = [&](int p) { return p >= 0 && p < mCount; };

    // 独立窗口先登记
    for (auto const& w : s.detached) {
        if (!validPage(w.page) || used[static_cast<size_t>(w.page)]) continue;
        used[static_cast<size_t>(w.page)] = true;
        Detached& d = mDet[static_cast<size_t>(w.page)];
        d.active    = true;
        d.opening   = false;
        d.closing   = false;
        d.restorePos = w.pos;
        if (w.w > 60.0f && w.h > 60.0f && std::isfinite(w.x) && std::isfinite(w.y)) {
            d.pos  = ImVec2(w.x, w.y);
            d.size = ImVec2(w.w, w.h);
            // 夹回可见区域，避免恢复出屏幕外找不回来
            ImGuiViewport* vp = ImGui::GetMainViewport();
            ImVec2 const   vpPos  = vp ? vp->Pos : ImVec2(0, 0);
            ImVec2 const   vpSize = vp ? vp->Size : ImVec2(1280, 800);
            d.pos.x = std::clamp(d.pos.x, vpPos.x + 6.0f, vpPos.x + std::max(6.0f, vpSize.x - d.size.x - 6.0f));
            d.pos.y = std::clamp(d.pos.y, vpPos.y + 6.0f, vpPos.y + std::max(6.0f, vpSize.y - d.size.y - 6.0f));
        } else {
            d.size = defaultDetachedSize(w.page);
            d.pos  = defaultDetachedPos(w.page, d.size);
        }
        d.geomInit = true;
        d.firstFrame = true;
        d.lastPos = d.pos;
        d.lastSize = d.size;
        mDetWinRect[static_cast<size_t>(w.page)] = Rect{d.pos.x, d.pos.y, d.pos.x + d.size.x, d.pos.y + d.size.y};
    }
    // 主窗口页签
    for (int p : s.order) {
        if (!validPage(p) || used[static_cast<size_t>(p)] || containsPage(mOrder, p)) continue;
        used[static_cast<size_t>(p)] = true;
        mOrder.push_back(p);
    }
    // 漏掉的页补到主窗口末尾
    for (int p = 0; p < mCount; ++p) {
        if (!used[static_cast<size_t>(p)]) mOrder.push_back(p);
    }
    // 独立窗口的恢复位置夹到合法范围
    for (int p = 0; p < mCount; ++p) {
        auto& d = mDet[p];
        if (d.active) d.restorePos = std::clamp(d.restorePos, 0, static_cast<int>(mOrder.size()));
    }
    if (validPage(s.active) && containsPage(mOrder, s.active)) mActive = s.active;
    else mActive = mOrder.empty() ? -1 : mOrder.front();
    mDirty = false;
}

void TabManager::dockAll() {
    std::vector<std::pair<int, int>> detached; // (restorePos, page)
    for (int p = 0; p < mCount; ++p) {
        auto& d = mDet[p];
        if (d.active && !d.closing) detached.emplace_back(d.restorePos, p);
    }
    if (detached.empty()) return;
    std::sort(detached.begin(), detached.end());
    for (auto const& [pos, page] : detached) {
        int const at = std::clamp(pos, 0, static_cast<int>(mOrder.size()));
        mOrder.insert(mOrder.begin() + at, page);
        mDet[page] = Detached{};
        if (mActive < 0) mActive = page;
    }
    for (auto& d : mDet) {
        if (d.closing) d = Detached{};
    }
    if (mActive < 0 && !mOrder.empty()) mActive = mOrder.front();
    if (mActive >= 0 && !containsPage(mOrder, mActive)) mActive = mOrder.empty() ? -1 : mOrder.front();
    mTabInit = false;
    mDirty   = true;
    resetDrag();
}

void TabManager::resetLayout() {
    // 恢复默认布局：所有独立窗口收回主窗口、页签顺序回到 0..N-1、当前页回到第一页
    for (auto& d : mDet) d = Detached{};
    mOrder.clear();
    for (int i = 0; i < mCount; ++i) mOrder.push_back(i);
    mActive  = mCount > 0 ? 0 : -1;
    mTabInit = false;
    resetDrag();
    mDirty = true;
}

void TabManager::resetTabAnim() { mTabInit = false; }

bool TabManager::takeDirty() {
    bool const d = mDirty;
    mDirty = false;
    return d;
}

TabManager::Rect TabManager::mainTabRect(int page) const {
    if (page < 0 || page >= mCount || mMainFrame < 0 || !containsPage(mOrder, page)) return Rect{};
    return Rect{mTabX[page], mRowY0, mTabX[page] + mTabWLast[page], mRowY0 + mRowH};
}

TabManager::Rect TabManager::detachedWindowRect(int page) const {
    if (page < 0 || page >= mCount) return Rect{};
    auto const& d = mDet[page];
    if (!d.active) return Rect{};
    return Rect{d.pos.x, d.pos.y, d.pos.x + d.size.x, d.pos.y + d.size.y};
}

TabManager::Rect TabManager::detachedTabRect(int page) const {
    if (page < 0 || page >= mCount) return Rect{};
    return mDetTabRect[static_cast<size_t>(page)];
}

// ---------------------------------------------------------------------------
// 几何辅助
// ---------------------------------------------------------------------------

void TabManager::computeWidths(float availW, float sc, float& pad, float widths[kMaxPages]) const {
    auto measure = [&](float p) {
        for (int i = 0; i < mCount; ++i) widths[i] = ImGui::CalcTextSize(pageName(i)).x + p * 2.0f;
    };
    auto sumOrder = [&]() {
        float s = 0.0f;
        for (int pg : mOrder) s += widths[pg];
        return s;
    };
    pad = 13.0f * sc;
    measure(pad);
    if (sumOrder() > availW - 2.0f) {
        pad = 6.0f;
        measure(pad);
    }
    if (sumOrder() > availW - 2.0f) {
        pad = 3.0f;
        measure(pad);
    }
}

int TabManager::insertionIndex(float mouseX, int excludePage) const {
    int   idx = 0;
    float x   = mRowX0;
    for (int pg : mOrder) {
        if (pg == excludePage) continue;
        float const cx = x + mTabWLast[pg] * 0.5f;
        if (mouseX > cx) ++idx;
        x += mTabWLast[pg];
    }
    return idx;
}

float TabManager::gapXFor(int index, int excludePage) const {
    float x = mRowX0;
    int   k = 0;
    for (int pg : mOrder) {
        if (pg == excludePage) continue;
        if (k == index) return x;
        x += mTabWLast[pg];
        ++k;
    }
    return x;
}

void TabManager::moveInOrder(int page, int index) {
    auto it = std::find(mOrder.begin(), mOrder.end(), page);
    if (it == mOrder.end()) return;
    int const from = static_cast<int>(it - mOrder.begin());
    mOrder.erase(it);
    int const at = std::clamp(index, 0, static_cast<int>(mOrder.size()));
    // 注意：先删后插，at == from 也要插回原位（否则页签会凭空消失——曾经把「地图」弄丢的 bug）
    mOrder.insert(mOrder.begin() + at, page);
    if (at != from) mDirty = true;
}

TabManager::Rect TabManager::slotRect(int page) const {
    float x = mRowX0;
    for (int pg : mOrder) {
        if (pg == page) {
            float const w = mTabWLast[pg] > 0.0f ? mTabWLast[pg] : mTabW[pg];
            return Rect{x, mRowY0, x + w, mRowY0 + mRowH};
        }
        x += mTabWLast[pg];
    }
    return Rect{mRowX0, mRowY0, mRowX0 + mTabWLast[page], mRowY0 + mRowH};
}

TabManager::Rect TabManager::rowRect() const { return Rect{mRowX0, mRowY0, mRowX1, mRowY0 + mRowH}; }

bool TabManager::mouseInMain(ImVec2 m) const {
    return m.x >= mMainMin.x && m.x <= mMainMax.x && m.y >= mMainMin.y && m.y <= mMainMax.y;
}

bool TabManager::mouseInRow(ImVec2 m) const {
    return m.x >= mRowX0 - 12.0f && m.x <= mRowX1 + 12.0f && m.y >= mRowY0 - 8.0f && m.y <= mRowY0 + mRowH + 10.0f;
}

void TabManager::hitTestTab(ImVec2 mouse, int& outPage) const {
    outPage = -1;
    if (mouse.y < mRowY0 - 2.0f || mouse.y > mRowY0 + mRowH + 4.0f) return;
    for (int pg : mOrder) {
        if (mDrag.dragging && pg == mDrag.page) continue;
        float const x = mTabX[pg];
        float const w = mTabWLast[pg] > 0.0f ? mTabWLast[pg] : mTabW[pg];
        if (mouse.x >= x - 2.0f && mouse.x <= x + w + 2.0f) {
            outPage = pg;
            return;
        }
    }
}

void TabManager::resetDrag() {
    mDrag        = Drag{};
    mDropIndex   = -1;
    mDropOutside = false;
    mDropGapX    = -1.0f;
}

// ---------------------------------------------------------------------------
// 状态变更
// ---------------------------------------------------------------------------

void TabManager::detachPage(int page, ImVec2 mouse, Style const& st) {
    if (page < 0 || page >= mCount) return;
    auto it = std::find(mOrder.begin(), mOrder.end(), page);
    if (it == mOrder.end()) return;
    int const pos = static_cast<int>(it - mOrder.begin());
    mOrder.erase(it);

    Detached& d = mDet[static_cast<size_t>(page)];
    d                 = Detached{};
    d.active          = true;
    d.opening         = true;
    d.openT           = 0.0f;
    d.restorePos      = pos;
    d.geomInit        = true;
    d.firstFrame      = false;
    d.focusPending    = true;
    if (d.size.x <= 60.0f || d.size.y <= 60.0f) d.size = defaultDetachedSize(page);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 const   vpPos  = vp ? vp->Pos : ImVec2(0, 0);
    ImVec2 const   vpSize = vp ? vp->Size : ImVec2(1280, 800);
    d.pos.x = std::clamp(mouse.x - 70.0f, vpPos.x + 6.0f, vpPos.x + std::max(6.0f, vpSize.x - d.size.x - 6.0f));
    d.pos.y = std::clamp(mouse.y - 24.0f, vpPos.y + 6.0f, vpPos.y + std::max(6.0f, vpSize.y - d.size.y - 6.0f));
    // 从落点附近稍微放大滑入
    d.openFromPos  = ImVec2(mouse.x - 36.0f, mouse.y - 16.0f);
    d.openFromSize = ImVec2(d.size.x * 0.90f, d.size.y * 0.90f);
    if (!st.animPage) {
        d.opening = false;
        d.openT   = 1.0f;
    }
    d.lastPos  = d.pos;
    d.lastSize = d.size;
    mDetWinRect[static_cast<size_t>(page)] = Rect{d.pos.x, d.pos.y, d.pos.x + d.size.x, d.pos.y + d.size.y};

    if (mActive == page) {
        if (mOrder.empty()) mActive = -1;
        else mActive = mOrder[static_cast<size_t>(std::min(pos, static_cast<int>(mOrder.size()) - 1))];
    }
    mDirty = true;
}

void TabManager::startMergeAnim(int page, int index, float startTabX, ImVec2 fromPos, ImVec2 fromSize, bool fromWindow) {
    if (page < 0 || page >= mCount) return;
    Detached& d = mDet[static_cast<size_t>(page)];
    if (!d.active || d.closing) return;
    if (containsPage(mOrder, page)) return;

    int const at = std::clamp(index < 0 ? d.restorePos : index, 0, static_cast<int>(mOrder.size()));
    mOrder.insert(mOrder.begin() + at, page);
    mActive = page;

    // 页签从落点滑入
    float const w = mTabWLast[page] > 0.0f ? mTabWLast[page] : mTabW[page];
    if (w > 0.0f) mTabWLast[page] = w;
    mTabX[page] = startTabX;

    Rect const slot = slotRect(page);
    if (mRowH <= 0.0f || slot.x1 - slot.x0 < 4.0f) {
        // 主窗口此刻没有画出页签栏：直接完成合并
        d = Detached{};
        mDirty = true;
        return;
    }
    d.closing         = true;
    d.closeT          = 0.0f;
    d.closeFromWindow = fromWindow;
    d.closeFromPos    = fromPos;
    d.closeFromSize   = fromSize;
    d.closeToPos      = ImVec2(slot.x0, slot.y0);
    d.closeToSize     = ImVec2(slot.x1 - slot.x0, slot.y1 - slot.y0);
    d.opening         = false;
    d.wasMoving       = false;
    mDirty = true;
}

void TabManager::mergeFromWindow(int page) {
    Detached& d = mDet[static_cast<size_t>(page)];
    if (!d.active || d.closing) return;
    ImVec2 const mouse = ImGui::GetIO().MousePos;
    int          idx   = -1;
    if (mMainFrame == ImGui::GetFrameCount() && mouseInMain(mouse) && mouseInRow(mouse)) idx = insertionIndex(mouse.x, -1);
    float const startTabX = (mMainFrame == ImGui::GetFrameCount() && mouseInMain(mouse)) ? mouse.x - mRowH * 0.6f
                                                                                       : d.pos.x + d.size.x * 0.3f;
    startMergeAnim(page, idx, startTabX, d.pos, d.size, true);
}

// ---------------------------------------------------------------------------
// 绘制：主窗口页签栏
// ---------------------------------------------------------------------------

void TabManager::drawTabShape(ImDrawList* dl, Rect r, char const* label, bool active, bool hover, ImVec4 const& accent, float fontSz) const {
    float const w     = r.x1 - r.x0;
    float const rowH  = r.y1 - r.y0;
    float const top   = r.y0 + 3.0f;
    float const base  = r.y1;
    if (!active && hover) {
        ImVec4 hc = ImGui::GetStyleColorVec4(ImGuiCol_TabHovered);
        hc.w      = 0.55f;
        dl->AddRectFilled(ImVec2(r.x0, top), ImVec2(r.x1, base), ImGui::GetColorU32(hc), 6.0f, ImDrawFlags_RoundCornersTop);
    }
    if (active) {
        dl->AddRectFilled(ImVec2(r.x0, top), ImVec2(r.x1, base + 3.0f), ImGui::GetColorU32(ImGuiCol_TabSelected), 6.0f, ImDrawFlags_RoundCornersTop);
        dl->AddRectFilled(ImVec2(r.x0 + 8.0f, top), ImVec2(r.x1 - 8.0f, top + 2.5f), ImGui::GetColorU32(accent), 2.0f);
    }
    ImVec2 const           ts   = ImGui::CalcTextSize(label);
    ImVec4                 tc   = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    if (!active && !hover) tc.w = 0.62f;
    ImVec2 const           tp(r.x0 + (w - ts.x) * 0.5f, top + (rowH - 3.0f - ts.y) * 0.5f);
    dl->AddText(ImGui::GetFont(), fontSz, tp, ImGui::GetColorU32(tc), label);
}

void TabManager::drawGhostTab(ImDrawList* dl, float x, float yCenter, float w, float h, int page, float alpha, ImVec4 const& accent) const {
    float const y0 = yCenter - h * 0.5f;
    float const y1 = yCenter + h * 0.5f;
    dl->AddRectFilled(ImVec2(x + 3.0f, y0 + 5.0f), ImVec2(x + w + 3.0f, y1 + 6.0f), ImGui::GetColorU32(ImVec4(0, 0, 0, 0.38f * alpha)), 7.0f);
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_TabSelected);
    bg.w      = std::min(1.0f, bg.w + 0.08f) * alpha;
    dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + w, y1), ImGui::GetColorU32(bg), 7.0f);
    ImVec4 bd = ImGui::GetStyleColorVec4(ImGuiCol_Border);
    bd.w      = 0.9f * alpha;
    dl->AddRect(ImVec2(x, y0), ImVec2(x + w, y1), ImGui::GetColorU32(bd), 7.0f, 0, 1.2f);
    dl->AddRectFilled(ImVec2(x + 8.0f, y0 + 2.0f), ImVec2(x + w - 8.0f, y0 + 4.5f), ImGui::GetColorU32(withA(accent, alpha)), 2.0f);
    char const* label = pageName(page);
    ImVec2 const ts   = ImGui::CalcTextSize(label);
    ImVec4 tc         = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    tc.w              = alpha;
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x + (w - ts.x) * 0.5f, y0 + (h - ts.y) * 0.5f), ImGui::GetColorU32(tc), label);
}

void TabManager::drawHint(ImDrawList* dl, float x, float y, char const* text) const {
    ImVec2 const ts = ImGui::CalcTextSize(text);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 const   vpPos  = vp ? vp->Pos : ImVec2(0, 0);
    ImVec2 const   vpSize = vp ? vp->Size : ImVec2(1280, 800);
    float const    px = std::clamp(x, vpPos.x + 8.0f + ts.x * 0.5f + 9.0f, vpPos.x + vpSize.x - 8.0f - ts.x * 0.5f - 9.0f);
    float const    py = std::clamp(y, vpPos.y + 8.0f, vpPos.y + vpSize.y - 10.0f - ts.y - 8.0f);
    ImVec2 const   p0(px - ts.x * 0.5f - 9.0f, py - 4.0f);
    ImVec2 const   p1(px + ts.x * 0.5f + 9.0f, py + ts.y + 4.0f);
    dl->AddRectFilled(p0, p1, IM_COL32(12, 14, 20, 225), 6.0f);
    dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 26), 6.0f, 0, 1.0f);
    dl->AddText(ImVec2(px - ts.x * 0.5f, py), IM_COL32(236, 238, 244, 255), text);
}

void TabManager::drawMainStrip(ImVec2 winMin, ImVec2 winMax, Style const& st) {
    if (mCount <= 0) return;
    mMainMin   = winMin;
    mMainMax   = winMax;
    mMainFrame = ImGui::GetFrameCount();

    // 正在拖动主窗口（拖标题栏/空白处）时，页签只随窗口刚性平移，不播放任何相对滑动动画
    ImGuiWindow* const mainWin   = ImGui::GetCurrentWindow();
    bool const         winMoving = (GImGui->MovingWindow != nullptr) && (GImGui->MovingWindow->RootWindow == mainWin->RootWindow);

    float const availW = std::max(40.0f, ImGui::GetContentRegionAvail().x);
    float const fontSz = ImGui::GetFontSize();
    float const sc     = std::clamp(fontSz / 18.0f, 0.86f, 1.30f);
    float const rowH   = std::max(fontSz + 12.0f, 32.0f * sc);

    ImVec2 const cur = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##navClassic", ImVec2(availW, rowH + 2.0f));
    ImVec2 const p0 = ImGui::GetItemRectMin();
    ImDrawList*  dl = ImGui::GetWindowDrawList();

    // 页签位置是屏幕坐标，而滑动动画的目标位置（p0.x + 累计宽度）会随主窗口整体移动每帧平移。
    // 若直接拿上一帧的 mTabX 朝新目标做指数滑动，拖动窗口时页签就会一直滞后/追赶窗口，看起来左右晃动。
    // 所以先按「页签行原点位移」把上一帧坐标整体平移，再做滑动：窗口自身的平移被完全抵消，
    // 动画只剩下页签之间的相对布局变化（让位 / 落位 / 合并），页签随窗口刚性同行。
    float const rowDX = mTabInit ? (p0.x - mRowX0) : 0.0f;
    if (rowDX != 0.0f) {
        for (int pg = 0; pg < mCount; ++pg) mTabX[pg] += rowDX;
    }

    mRowX0 = p0.x;
    mRowY0 = p0.y;
    mRowH  = rowH;
    mRowX1 = p0.x + availW;

    float pad = 13.0f * sc;
    float widths[kMaxPages] = {};
    computeWidths(availW, sc, pad, widths);
    for (int i = 0; i < mCount; ++i) mTabWLast[i] = widths[i];

    ImGuiIO const& io      = ImGui::GetIO();
    ImVec2 const   mouse   = io.MousePos;
    bool const     hovered = ImGui::IsItemHovered();
    bool const     down    = ImGui::IsMouseDown(ImGuiMouseButton_Left);

    // 1) 按下页签：立即选中；开始拖动候选
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !mDrag.active && !mDrag.dragging) {
        int hit = -1;
        hitTestTab(mouse, hit);
        if (hit >= 0) {
            mDrag.active       = true;
            mDrag.dragging     = false;
            mDrag.fromDetached = false;
            mDrag.page         = hit;
            mDrag.pressMouse   = mouse;
            mDrag.grabDX       = mouse.x - mTabX[hit];
            mDrag.width        = widths[hit];
            mDrag.x            = mTabX[hit];
            if (mActive != hit) {
                mActive = hit;
                mDirty  = true;
            }
        }
    }

    // 2) 主窗口来源：拖动阈值 + 幽灵位置
    if (mDrag.active && !mDrag.fromDetached && mDrag.page >= 0) {
        if (down && !mDrag.dragging) {
            if (std::fabs(mouse.x - mDrag.pressMouse.x) > kDragSlop || std::fabs(mouse.y - mDrag.pressMouse.y) > kDragSlop) {
                mDrag.dragging = true;
                mDrag.width    = widths[mDrag.page];
            }
        }
        if (mDrag.dragging) {
            mDrag.x               = mouse.x - mDrag.grabDX;
            mTabX[mDrag.page]     = mDrag.x;
        }
    }

    // 3) 落点：是否在主窗口内 / 页签栏内；独立窗口来源也更新（供独立窗口松开时合并）
    mOverMain   = mouseInMain(mouse);
    mOverTabBar = mOverMain && mouseInRow(mouse);
    int const exclude = (mDrag.dragging && !mDrag.fromDetached) ? mDrag.page : -1;
    mDropIndex  = (mDrag.dragging && mOverTabBar) ? insertionIndex(mouse.x, exclude) : -1;
    mDropOutside = (mDrag.dragging && !mDrag.fromDetached && !mOverMain);
    mDropGapX   = (mDropIndex >= 0) ? gapXFor(mDropIndex, exclude) : -1.0f;

    // 4) 布局目标与滑动动画
    std::vector<int> layout;
    layout.reserve(mOrder.size() + 1);
    if (mDrag.dragging && !mDrag.fromDetached) {
        for (int pg : mOrder) if (pg != mDrag.page) layout.push_back(pg);
        if (mDropIndex >= 0) layout.insert(layout.begin() + std::min<ptrdiff_t>(mDropIndex, static_cast<ptrdiff_t>(layout.size())), mDrag.page);
    } else if (mDrag.dragging && mDrag.fromDetached) {
        layout = mOrder;
        if (mDropIndex >= 0) layout.insert(layout.begin() + std::min<ptrdiff_t>(mDropIndex, static_cast<ptrdiff_t>(layout.size())), mDrag.page);
    } else {
        layout = mOrder;
    }
    float targetX[kMaxPages];
    for (int i = 0; i < kMaxPages; ++i) targetX[i] = -1.0f;
    {
        float x = p0.x;
        for (int pg : layout) {
            targetX[pg] = x;
            x += widths[pg];
        }
    }
    // 拖动主窗口期间直接到位（配合上方 rowDX 平移，页签与窗口严格同步）；未拖动窗口时保留原有滑动动画
    bool const anim = st.animNav && !winMoving;
    if (!mTabInit || !anim) {
        for (int pg : layout) mTabX[pg] = targetX[pg];
        mTabInit = true;
    } else {
        float const k = 1.0f - std::exp(-st.dt * kTabAnimK);
        for (int pg = 0; pg < mCount; ++pg) {
            if (mDrag.dragging && pg == mDrag.page) {
                mTabX[pg] = mDrag.x;
                continue;
            }
            if (targetX[pg] < 0.0f) continue;
            float const d = targetX[pg] - mTabX[pg];
            if (std::fabs(d) < 0.25f) mTabX[pg] = targetX[pg];
            else mTabX[pg] += d * k;
        }
    }
    if (mDrag.dragging && mDrag.page >= 0) mTabX[mDrag.page] = mDrag.x;

    // 5) 松开（仅主窗口来源；独立窗口来源在 drawDetachedWindows 里收尾）
    if (mDrag.active && !mDrag.fromDetached && !down) {
        if (mDrag.dragging && mDrag.page >= 0) {
            int const  page = mDrag.page;
            bool const out  = mDropOutside;
            int const  di   = mDropIndex;
            resetDrag();
            if (out) {
                logf("detach page=%d mouse=(%.0f,%.0f)", page, mouse.x, mouse.y);
                detachPage(page, mouse, st);
            } else if (di >= 0) {
                logf("reorder page=%d toIndex=%d", page, di);
                moveInOrder(page, di);
            }
            // 其余情况：取消（页签滑回原位）
        } else {
            resetDrag();
        }
        mDropIndex   = -1;
        mDropOutside = false;
        mDropGapX    = -1.0f;
    }

    // 6) 绘制
    float const  baseY = p0.y + rowH;
    ImVec4 const accent = st.accent;
    dl->AddRectFilled(ImVec2(p0.x, baseY - 1.0f), ImVec2(p0.x + availW, baseY), ImGui::GetColorU32(ImGuiCol_Separator));

    int hoverPage = -1;
    if (!mDrag.dragging && hovered) {
        hitTestTab(mouse, hoverPage);
        if (hoverPage == mActive) hoverPage = -1;
    }
    for (int pg : mOrder) {
        if (mDrag.dragging && pg == mDrag.page) continue;
        Rect const r{mTabX[pg], p0.y, mTabX[pg] + widths[pg], baseY};
        drawTabShape(dl, r, pageName(pg), pg == mActive, pg == hoverPage, accent, fontSz);
    }

    // 插入指示条
    if (mDrag.dragging && mDropIndex >= 0 && mDropGapX >= 0.0f) {
        float const gx = mDropGapX;
        dl->AddRectFilled(ImVec2(gx - 7.0f, p0.y + 4.0f), ImVec2(gx + 7.0f, baseY + 2.0f), ImGui::GetColorU32(withA(accent, 0.22f)), 4.0f);
        dl->AddRectFilled(ImVec2(gx - 2.0f, p0.y + 5.0f), ImVec2(gx + 2.0f, baseY + 1.0f), ImGui::GetColorU32(accent), 2.0f);
    }
    // 独立窗口的页签拖到主窗口内容区：整行高亮提示可合并
    if (mDrag.dragging && mDrag.fromDetached && mOverMain && mDropIndex < 0) {
        dl->AddRect(ImVec2(p0.x - 4.0f, p0.y - 2.0f), ImVec2(p0.x + availW + 4.0f, baseY + 2.0f), ImGui::GetColorU32(accent), 6.0f, 0, 2.0f);
    }
    ImGui::Dummy(ImVec2(0.0f, 2.0f * sc));
}

// ---------------------------------------------------------------------------
// 绘制：独立窗口
// ---------------------------------------------------------------------------

void TabManager::drawDetachedWindows(Style const& st, std::function<void(int page)> const& drawContent) {
    ImGuiContext& g     = *GImGui;
    int const     frame = ImGui::GetFrameCount();
    ImVec2 const  mouse = ImGui::GetIO().MousePos;
    bool const    down  = ImGui::IsMouseDown(ImGuiMouseButton_Left);

    for (int page = 0; page < mCount; ++page) {
        Detached& d = mDet[static_cast<size_t>(page)];
        if (!d.active || d.closing) continue;

        if (!d.geomInit) {
            d.size     = defaultDetachedSize(page);
            d.pos      = defaultDetachedPos(page, d.size);
            d.geomInit = true;
            d.firstFrame = true;
            d.lastPos  = d.pos;
            d.lastSize = d.size;
        }

        if (d.opening) {
            d.openT = std::min(1.0f, d.openT + (st.animPage ? st.dt / kDetachAnim : 1.0f));
            if (d.openT >= 1.0f) d.opening = false;
        }
        float const  t     = d.opening ? easeOutCubic(d.openT) : 1.0f;
        ImVec2 const wpos  = d.opening ? lerpV(d.openFromPos, d.pos, t) : d.pos;
        ImVec2 const wsize = d.opening ? lerpV(d.openFromSize, d.size, t) : d.size;
        float const  alpha = d.opening ? std::clamp(t * 1.15f, 0.0f, 1.0f) : 1.0f;

        bool const first = d.firstFrame;
        if (d.opening || first) {
            ImGui::SetNextWindowPos(wpos, ImGuiCond_Always);
            ImGui::SetNextWindowSize(wsize, ImGuiCond_Always);
        }
        if (d.focusPending) {
            ImGui::SetNextWindowFocus();
            d.focusPending = false;
        }
        ImGui::SetNextWindowSizeConstraints(ImVec2(340.0f, 220.0f), ImVec2(FLT_MAX, FLT_MAX));
        bool const pushA = alpha < 0.999f;
        if (pushA) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);

        char title[160];
        std::snprintf(title, sizeof(title), "BediEditor - %s###BediEditorDet%d", pageName(page), page);
        bool open    = true;
        bool visible = ImGui::Begin(title, &open, ImGuiWindowFlags_NoCollapse);

        ImVec2 const actualPos  = ImGui::GetWindowPos();
        ImVec2 const actualSize = ImGui::GetWindowSize();
        ImGuiWindow* cur        = ImGui::GetCurrentWindow();
        // 独立窗口始终置于显示最前：被主窗口盖住时不会“找不到”（仍可用 X / 合并按钮 / 拖标题栏收回）
        ImGui::BringWindowToDisplayFront(cur);
        bool const   moving     = (g.MovingWindow == cur);
        bool const   overMain   = (mMainFrame == frame) && mouseInMain(mouse);
        bool const   inRow      = (mMainFrame == frame) && mouseInRow(mouse);
        bool         merge      = !open || (d.wasMoving && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && overMain);
        d.wasMoving             = moving;

        if (!d.opening) {
            if (std::fabs(actualPos.x - d.lastPos.x) > 0.5f || std::fabs(actualPos.y - d.lastPos.y) > 0.5f
                || std::fabs(actualSize.x - d.lastSize.x) > 0.5f || std::fabs(actualSize.y - d.lastSize.y) > 0.5f) {
                d.pos      = actualPos;
                d.size     = actualSize;
                d.lastPos  = actualPos;
                d.lastSize = actualSize;
                mDirty     = true;
            }
        }
        mDetWinRect[static_cast<size_t>(page)] = Rect{actualPos.x, actualPos.y, actualPos.x + actualSize.x, actualPos.y + actualSize.y};
        d.titleH = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y * 2.0f;

        if (merge) {
            ImGui::End();
            if (pushA) ImGui::PopStyleVar();
            int          idx       = -1;
            int const    frameNow  = ImGui::GetFrameCount();
            bool const   overNow   = (mMainFrame == frameNow) && mouseInMain(mouse);
            bool const   rowNow    = (mMainFrame == frameNow) && mouseInRow(mouse);
            if (open && overNow && rowNow) idx = insertionIndex(mouse.x, -1);
            float const  startTabX = overNow ? (mouse.x - mRowH * 0.6f) : (actualPos.x + actualSize.x * 0.3f);
            startMergeAnim(page, idx, startTabX, actualPos, actualSize, true);
            if (st.mainWindowTitle) ImGui::SetWindowFocus(st.mainWindowTitle);
            continue;
        }

        if (visible) {
            // ---- 迷你页签条（单个页签）+ 合并按钮 + 拖回合并 ----
            float const availW = std::max(40.0f, ImGui::GetContentRegionAvail().x);
            float const fontSz = ImGui::GetFontSize();
            float const sc     = std::clamp(fontSz / 18.0f, 0.86f, 1.30f);
            float const rowH   = std::max(fontSz + 12.0f, 32.0f * sc);
            float const tabW   = ImGui::CalcTextSize(pageName(page)).x + 26.0f * sc + 8.0f;
            float const btnW   = ImGui::CalcTextSize("合并回主窗口").x + ImGui::GetStyle().FramePadding.x * 2.0f;
            float const btnH   = ImGui::GetFrameHeight();
            // 页签摸得着的区域不含右侧按钮，避免 InvisibleButton 抢走按钮的点击
            float const tabAreaW = std::max(60.0f, availW - btnW - 10.0f);

            ImGui::InvisibleButton("##detTab", ImVec2(tabAreaW, rowH + 2.0f));
            ImVec2 const p0  = ImGui::GetItemRectMin();
            ImVec2 const afterRow = ImGui::GetCursorScreenPos();
            ImDrawList*  ddl = ImGui::GetWindowDrawList();
            float const  baseY = p0.y + rowH;

            Rect const tabR{p0.x, p0.y, p0.x + tabW, baseY};
            mDetTabRect[static_cast<size_t>(page)] = tabR;

            bool const hovered = ImGui::IsItemHovered();
            bool const inTab   = hovered && mouse.x >= p0.x - 2.0f && mouse.x <= p0.x + tabW + 2.0f;
            bool const myDrag  = mDrag.active && mDrag.fromDetached && mDrag.page == page;

            if (inTab && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !mDrag.active && !mDrag.dragging) {
                mDrag.active       = true;
                mDrag.dragging     = false;
                mDrag.fromDetached = true;
                mDrag.page         = page;
                mDrag.pressMouse   = mouse;
                mDrag.grabDX       = mouse.x - p0.x;
                mDrag.width        = tabW;
                mDrag.x            = p0.x;
            }
            if (myDrag) {
                if (down) {
                    if (!mDrag.dragging && (std::fabs(mouse.x - mDrag.pressMouse.x) > kDragSlop || std::fabs(mouse.y - mDrag.pressMouse.y) > kDragSlop)) {
                        mDrag.dragging = true;
                        mDrag.width    = tabW;
                    }
                    if (mDrag.dragging) {
                        mDrag.x     = mouse.x - mDrag.grabDX;
                        mTabX[page] = mDrag.x;
                    }
                } else {
                    bool const  dragging = mDrag.dragging;
                    float const startX   = mDrag.x;
                    float const dragW    = mDrag.width;
                    resetDrag();
                    if (dragging) {
                        bool const overNow = (mMainFrame == ImGui::GetFrameCount()) && mouseInMain(mouse);
                        bool const rowNow  = (mMainFrame == ImGui::GetFrameCount()) && mouseInRow(mouse);
                        if (overNow) {
                            int const    idx   = rowNow ? insertionIndex(mouse.x, -1) : -1;
                            ImVec2 const fromP(startX, mouse.y - mRowH * 0.5f);
                            ImVec2 const fromS(dragW, mRowH > 0.0f ? mRowH : rowH);
                            startMergeAnim(page, idx, startX, fromP, fromS, false);
                            if (st.mainWindowTitle) ImGui::SetWindowFocus(st.mainWindowTitle);
                        }
                    }
                }
            }

            // 分隔线（整行）、页签、提示、右侧「合并回主窗口」按钮
            ddl->AddRectFilled(ImVec2(p0.x, baseY - 1.0f), ImVec2(p0.x + availW, baseY), ImGui::GetColorU32(ImGuiCol_Separator));
            bool const showTab = !(myDrag && mDrag.dragging);
            if (showTab) drawTabShape(ddl, tabR, pageName(page), true, false, st.accent, fontSz);

            char const* hint = "拖动页签或标题栏到主窗口可合并";
            ImVec2 const hs  = ImGui::CalcTextSize(hint);
            float const  hintX = p0.x + tabW + 14.0f;
            float const  hintY = p0.y + (rowH - hs.y) * 0.5f;
            if (hintX + hs.x + 10.0f + btnW < p0.x + availW) {
                ImVec4 tc = ImGui::GetStyleColorVec4(ImGuiCol_Text);
                tc.w      = 0.5f;
                ddl->AddText(ImVec2(hintX, hintY), ImGui::GetColorU32(tc), hint);
            }
            ImGui::SetCursorScreenPos(ImVec2(p0.x + availW - btnW, p0.y + (rowH - btnH) * 0.5f));
            bool const mergeBtn = ImGui::Button("合并回主窗口");
            if (mergeBtn) {
                float const sx = actualPos.x + actualSize.x * 0.3f;
                startMergeAnim(page, -1, sx, actualPos, actualSize, true);
                if (st.mainWindowTitle) ImGui::SetWindowFocus(st.mainWindowTitle);
            }
            ImGui::SetCursorScreenPos(afterRow);
            if (mergeBtn) {
                ImGui::End();
                if (pushA) ImGui::PopStyleVar();
                continue;
            }

            // ---- 页面内容 ----
            ImGui::PushID(page);
            if (drawContent) drawContent(page);
            ImGui::PopID();
        }

        ImGui::End();
        if (pushA) ImGui::PopStyleVar();
        d.firstFrame = false;
        if (d.opening) {
            // 打开动画期间保持目标几何为 d.pos/d.size（不改写）
        }
    }

    // 兜底：独立窗口页签拖动若因窗口折叠/隐藏而未被收尾，松开后取消
    if (mDrag.active && mDrag.fromDetached && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        resetDrag();
    }

    // 多窗口模式下拉菜单（ComboBox 弹层等）被藏在后面点不中：
    // 每个独立窗口在绘制开头都会 BringWindowToDisplayFront（保证盖在主窗口上），
    // 于是后面绘制的独立窗口会把前面窗口刚打开的弹层压到下面。所有独立窗口画完后，
    // 把当前打开的弹层重新提到最前；下一帧的命中测试也会以弹层优先，下拉即可正常点选。
    for (int i = 0; i < g.OpenPopupStack.Size; ++i) {
        if (g.OpenPopupStack[i].Window) ImGui::BringWindowToDisplayFront(g.OpenPopupStack[i].Window);
    }
}

// ---------------------------------------------------------------------------
// 前景层：拖动幽灵 / 合并动画 / 提示
// ---------------------------------------------------------------------------

void TabManager::drawOverlay(Style const& st) {
    ImDrawList* dl     = ImGui::GetForegroundDrawList();
    ImVec2 const mouse = ImGui::GetIO().MousePos;
    int const     frame = ImGui::GetFrameCount();
    bool const inMainFrame = (mMainFrame == frame);

    // 1) 合并收窗动画
    for (int page = 0; page < mCount; ++page) {
        Detached& d = mDet[static_cast<size_t>(page)];
        if (!d.active || !d.closing) continue;
        d.closeT = std::min(1.0f, d.closeT + (st.animPage ? st.dt / kMergeAnim : 1.0f));
        float const t = easeInOutCubic(d.closeT);
        ImVec2 const p = lerpV(d.closeFromPos, d.closeToPos, t);
        ImVec2 const s = lerpV(d.closeFromSize, d.closeToSize, t);
        float const  alpha = 1.0f - 0.75f * t;
        if (d.closeFromWindow) {
            ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
            bg.w      = std::min(1.0f, bg.w) * alpha;
            dl->AddRectFilled(p, ImVec2(p.x + s.x, p.y + s.y), ImGui::GetColorU32(bg), 8.0f * (1.0f - t) + 3.0f);
            ImVec4 bd = ImGui::GetStyleColorVec4(ImGuiCol_Border);
            bd.w      = 0.85f * alpha;
            dl->AddRect(p, ImVec2(p.x + s.x, p.y + s.y), ImGui::GetColorU32(bd), 8.0f * (1.0f - t) + 3.0f, 0, 1.4f);
            // 顶部主题色条 + 标题
            float const barH = std::max(3.0f, 6.0f * (1.0f - t) + 2.0f);
            if (s.x > 40.0f && s.y > 12.0f) {
                dl->AddRectFilled(p, ImVec2(p.x + s.x, p.y + barH), ImGui::GetColorU32(withA(st.accent, alpha)), 4.0f, ImDrawFlags_RoundCornersTop);
                char title[96];
                std::snprintf(title, sizeof(title), "BediEditor - %s", pageName(page));
                ImVec4 tc = ImGui::GetStyleColorVec4(ImGuiCol_Text);
                tc.w      = alpha;
                if (s.x > 90.0f && s.y > 22.0f) dl->AddText(ImVec2(p.x + 10.0f, p.y + 8.0f), ImGui::GetColorU32(tc), title);
            }
        } else {
            float const rowH = mRowH > 0.0f ? mRowH : std::max(ImGui::GetFontSize() + 12.0f, 32.0f);
            drawGhostTab(dl, p.x, p.y + s.y * 0.5f, s.x, s.y > 0.0f ? s.y : rowH, page, alpha, st.accent);
        }
        if (d.closeT >= 1.0f) {
            d = Detached{};
        }
    }

    // 2) 拖动幽灵 + 提示
    if (mDrag.dragging && mDrag.page >= 0 && mDrag.page < mCount) {
        float const fontSz = ImGui::GetFontSize();
        float const sc     = std::clamp(fontSz / 18.0f, 0.86f, 1.30f);
        float const rowH   = std::max(fontSz + 12.0f, 32.0f * sc);
        float const w      = mDrag.width > 0.0f ? mDrag.width : mTabWLast[mDrag.page];
        drawGhostTab(dl, mDrag.x, mouse.y, w, rowH, mDrag.page, 0.94f, st.accent);
        char const* hint = nullptr;
        if (mDrag.fromDetached) {
            if (inMainFrame && mOverMain) hint = "松开：合并回主窗口";
            else hint = "拖回主窗口可合并";
        } else {
            if (!inMainFrame) hint = nullptr;
            else if (mDropOutside) hint = "松开：在新窗口打开";
            else if (mDropIndex >= 0) hint = nullptr;
            else hint = "拖到窗口外可新建窗口";
        }
        if (hint) drawHint(dl, mDrag.x + w * 0.5f, mouse.y + rowH * 0.5f + 12.0f, hint);
    }

    // 3) 独立窗口被标题栏拖动时的合并提示
    if (!mDrag.dragging && inMainFrame) {
        for (int page = 0; page < mCount; ++page) {
            Detached const& d = mDet[static_cast<size_t>(page)];
            if (!d.active || d.closing || !d.wasMoving) continue;
            if (!mOverMain) break;
            if (mOverTabBar) {
                Rect const rr = rowRect();
                float const gx = gapXFor(insertionIndex(mouse.x, -1), -1);
                dl->AddRect(ImVec2(rr.x0 - 4.0f, rr.y0 - 2.0f), ImVec2(rr.x1 + 4.0f, rr.y1 + 2.0f), ImGui::GetColorU32(st.accent), 6.0f, 0, 2.0f);
                dl->AddRectFilled(ImVec2(gx - 2.0f, rr.y0 + 5.0f), ImVec2(gx + 2.0f, rr.y1 + 1.0f), ImGui::GetColorU32(st.accent), 2.0f);
            }
            drawHint(dl, mouse.x, mouse.y + 22.0f, "松开：合并回主窗口");
            break;
        }
    }
}

} // namespace bedieditor
