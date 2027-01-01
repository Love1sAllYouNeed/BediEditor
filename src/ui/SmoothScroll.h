#pragma once

#include "ui/UiTheme.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>

// 平滑滚动辅助（与 NbtTreeView 相同的缓动模式：滚轮累积到目标值，1 - exp(-dt * 14) 缓动）：
//   ImGui 的 SetScrollY 要到下一帧 Begin 才生效；直接让 ImGui 处理滚轮会先硬跳一帧再被缓动拉回。
//   这里在 Begin / BeginChild 之前用 SetNextWindowScroll 指定本帧滚动位置，让缓动与滚轮在同一帧生效。
//
// 用法（每个可滚动窗口 / 子列表一个 ScrollState；建议用函数内 static 保存状态）：
//   static smooth::ScrollState s_scroll;
//   s_scroll.preBegin(ImGui::GetIO().MouseWheel, smooth::wheelBlocked()); // Begin / BeginChild 之前
//   ImGui::BeginChild("##list", ...);
//   s_scroll.postBegin();                                                 // Begin / BeginChild 之后
//   ... 绘制列表内容 ...
//   s_scroll.postContent(ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem),
//                        ImGui::GetScrollMaxY());                        // 内容末尾、EndChild 之前
//   ImGui::EndChild();
//
// 行为：
//   - 仅当上一帧滚轮落在目标窗口 / 列表“自身”上（不含子窗口；由 postContent 的 hovered 决定）时接管滚轮；
//     弹窗打开 / 文本输入中由 blocked 让位（wheelBlocked() 统一判断）；
//   - 滚轮缓动到目标位置；目标与显示位置都钳制到上一帧的最大滚动量；
//   - 按住左键（拖滚动条 / 点条目）立即让位给原生滚动；滚轮停止后与原生滚动位置同步；
//   - 关闭「界面平滑滚动」（UiTheme::animScroll()，受总开关约束）时完全不干预，ImGui 原生滚动保持不变；
//   - 目标窗口 / 列表本帧未绘制时（页面被切走）不会用陈旧状态误触发；
//   - hold=true 时把滚动位置冻结在上一帧位置（关闭淡出等禁止滚动的场合）；
//   - 子列表（postContent 默认登记自己的窗口矩形）会登记滚动区域：主窗口调用 preBegin(..., excludeChildAreas=true)
//     时若当前鼠标落在任一子列表矩形内，就不接管滚轮，避免滚轮落在列表上时主窗口同时滚动。
namespace bedieditor::smooth {

// 滚轮是否应让位（文本输入中 / 任意弹窗打开 / 按住 Ctrl——ImGui 原生滚动在 Ctrl 按下时也不滚动）
inline bool wheelBlocked() {
    ImGuiIO const& io = ImGui::GetIO();
    return io.WantTextInput || io.KeyCtrl || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
}

// 全局滚动屏蔽（关闭淡出等）：置位时所有 ScrollState 冻结在上一帧位置、不接管滚轮。
// 由 EditorWindow 在关闭淡出期间置位（并在每帧绘制结束/提前返回时复位）。
inline bool gBlockScroll = false;

// 子列表滚动区域登记（上一帧的窗口矩形 + 帧号 + 所属 ScrollState），最多 8 个并发子列表
struct ScrollArea {
    ImVec2       min{};
    ImVec2       max{};
    int          frame = -1;
    void const*  owner = nullptr;
};
inline std::array<ScrollArea, 8> gScrollAreas{};

// 当前鼠标是否落在上一帧登记的任一子列表滚动区域上
inline bool mouseOverScrollArea() {
    if (!ImGui::IsMousePosValid()) return false;
    int const frame = ImGui::GetFrameCount();
    for (auto const& a : gScrollAreas) {
        if (a.owner != nullptr && a.frame == frame - 1 && a.max.x > a.min.x && a.max.y > a.min.y
            && ImGui::IsMouseHoveringRect(a.min, a.max, false)) {
            return true;
        }
    }
    return false;
}

class ScrollState {
public:
    // Begin / BeginChild 之前调用；返回本帧是否调用了 SetNextWindowScroll。
    // hold=true：冻结在上一帧滚动位置（优先于 smooth / 滚轮判断）。
    // excludeChildAreas=true（仅主窗口用）：当前鼠标在任一子列表滚动区域上时不接管滚轮。
    bool preBegin(float wheel, bool blocked, bool hold = false, bool excludeChildAreas = false) {
        mApplied = false;
        if (hold || gBlockScroll) {
            mActive  = false;
            mApplied = true;
            ImGui::SetNextWindowScroll(ImVec2(-1.0f, mLastScroll));
            return true;
        }
        bool const smooth = UiTheme::getInstance().animScroll();
        if (!smooth) {
            mActive = false;
            return false;
        }
        int const  frame       = ImGui::GetFrameCount();
        // 上一帧悬停 + 当前鼠标仍在上一帧记录的窗口/列表矩形内（避免鼠标刚移出列表的那一帧仍滚动列表）
        bool const mouseInRect = ImGui::IsMousePosValid() && mRectMax.x > mRectMin.x && mRectMax.y > mRectMin.y
                              && ImGui::IsMouseHoveringRect(mRectMin, mRectMax, false);
        bool const hoveredPrev = mHovered && mHoveredFrame == frame - 1 && mouseInRect;
        bool const overChild   = excludeChildAreas && mouseOverScrollArea();
        // 可滚动的前提：上一帧有溢出内容或正停在非零位置（地图页等无滚动内容的页面不接管滚轮）
        bool const canScroll   = mMaxScroll > 0.5f || mLastScroll > 0.5f;
        bool const wheelNow =
            hoveredPrev && !overChild && wheel != 0.0f && !blocked && canScroll && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (wheelNow) {
            if (!mActive) {
                mActive = true;
                mShown  = mLastScroll;
                mTarget = mLastScroll;
            }
            mTarget = std::clamp(mTarget - wheel * (ImGui::GetFontSize() * 3.0f), 0.0f, mMaxScroll);
        } else if (mActive && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || overChild)) {
            // 按住左键（拖滚动条 / 点条目 / 框选）或滚轮落到子列表：让位给原生滚动 / 子列表
            mActive = false;
        }
        if (!mActive) return false;

        mTarget = std::clamp(mTarget, 0.0f, mMaxScroll);
        float const k = 1.0f - std::exp(-UiTheme::getInstance().dt() * 14.0f);
        mShown += (mTarget - mShown) * k;
        if (std::fabs(mTarget - mShown) < 0.35f) {
            mShown  = mTarget;
            mActive = false;
        }
        mShown   = std::clamp(mShown, 0.0f, mMaxScroll);
        mApplied = true;
        ImGui::SetNextWindowScroll(ImVec2(-1.0f, mShown));
        return true;
    }

    // Begin / BeginChild 之后调用：记录本帧实际滚动位置；未在缓动时与原生滚动同步。
    void postBegin() {
        mLastScroll = ImGui::GetScrollY();
        bool const smooth = UiTheme::getInstance().animScroll();
        if (!smooth || (!mActive && !mApplied)) {
            mShown = mTarget = mLastScroll;
        }
    }

    // 内容绘制完、End / EndChild 之前调用（记录本帧最大滚动量与本帧是否悬停目标窗口自身）。
    // registerArea=true（默认，子列表用）：把窗口矩形登记为“子列表滚动区域”，供主窗口排除；
    // 主窗口自身调用时传 false（主窗口矩形包含子列表，不能用来排除）。
    void postContent(bool hovered, float maxScroll, bool registerArea = true) {
        mHovered      = hovered;
        mHoveredFrame = ImGui::GetFrameCount();
        mMaxScroll    = std::max(0.0f, maxScroll);
        mTarget       = std::clamp(mTarget, 0.0f, mMaxScroll);
        mShown        = std::clamp(mShown, 0.0f, mMaxScroll);
        // 记录本帧窗口/列表矩形（下一帧 preBegin 用当前鼠标位置复核，避免鼠标移出后仍滚动）
        mRectMin = ImGui::GetWindowPos();
        ImVec2 const sz = ImGui::GetWindowSize();
        mRectMax = ImVec2(mRectMin.x + sz.x, mRectMin.y + sz.y);
        if (!registerArea) return;
        int const frame = ImGui::GetFrameCount();
        int       slot  = -1;
        for (int i = 0; i < static_cast<int>(gScrollAreas.size()); ++i) {
            if (gScrollAreas[static_cast<size_t>(i)].owner == this) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            for (int i = 0; i < static_cast<int>(gScrollAreas.size()); ++i) {
                auto const& a = gScrollAreas[static_cast<size_t>(i)];
                if (a.owner == nullptr || a.frame < frame - 1) {
                    slot = i;
                    break;
                }
            }
        }
        if (slot >= 0) {
            ScrollArea& a = gScrollAreas[static_cast<size_t>(slot)];
            a.min         = mRectMin;
            a.max         = mRectMax;
            a.frame       = frame;
            a.owner       = this;
        }
    }

    // 页面切换 / 重新打开 / 关闭：中止缓动，下一帧 postBegin 会重新同步到实际滚动位置。
    void cancel() {
        mActive  = false;
        mApplied = false;
        mShown   = mTarget = mLastScroll;
    }

    bool  active() const { return mActive; }
    float lastScroll() const { return mLastScroll; }

private:
    bool  mActive       = false;
    bool  mApplied      = false; // 本帧 preBegin 是否调用了 SetNextWindowScroll
    bool  mHovered      = false; // 上一帧目标窗口 / 列表自身是否悬停（不含子窗口）
    int   mHoveredFrame = -2;    // 记录悬停时的帧号，避免页面未绘制时用陈旧状态误接管滚轮
    float mShown        = 0.0f;  // 当前显示滚动位置
    float mTarget       = 0.0f;  // 目标滚动位置
    float mLastScroll   = 0.0f;  // 上一帧实际滚动位置（下一帧缓动基准）
    float mMaxScroll    = 0.0f;  // 上一帧最大滚动量
    ImVec2 mRectMin{};           // 上一帧窗口/列表矩形（屏幕坐标）
    ImVec2 mRectMax{};
};

} // namespace bedieditor::smooth
