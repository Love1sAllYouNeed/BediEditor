#pragma once

#include "ui/SmoothScroll.h"
#include "ui/TabManager.h"

#include <chrono>

namespace bedieditor {

// 编辑器主窗口：顶部导航（经典页签 / 胶囊导航）+ 页面（地图 / 方块信息 / 实体 / 玩家 /
// 结构 / 区块 / 群系 / 设置 / 关于）。页面切换带淡入动画，主题切换由 UiTheme 做平滑渐变。
// 经典页签由 TabManager 管理：可拖动排序、拖出主窗口成为独立窗口、再拖回合并（均带动画）；
// 胶囊导航不支持拖动排序/分离（切到胶囊导航时会自动把所有独立窗口合并回来）。
// 关闭时（X / Esc / 快捷键）在「页面 / 窗口淡入淡出」动画开启时播放约 0.20s 淡出；淡出期间
// isOpen() 仍为 true（DX11Hook / InputHandler 继续按打开处理），淡出结束后才恢复鼠标状态。
class EditorWindow {
public:
    static EditorWindow& getInstance();

    // 打开/关闭：打开时重置地图视图；关闭在动画开启时进入淡出（isClosing()=true，isOpen() 仍为 true），
    // 关闭淡出中再次 setOpen(true) 会取消淡出、保持打开（不重置地图视图）；动画关闭时立即关闭。
    void setOpen(bool open);
    bool isOpen() const { return mOpen; }
    // 是否正在关闭（淡出中，或动画关闭时等待最后一帧让 NBT 树/物品栏弹窗收尾）：期间仍视为打开；
    // Esc 忽略、开关可取消关闭
    bool isClosing() const { return mClosing || mFlushClosePending; }
    // 重置导航栏布局：恢复原始页签顺序、合并所有独立窗口、回到地图页（设置页「重置导航栏布局」按钮调用）
    void resetTabLayout();

    // 由 DX11Hook 每帧在 NewFrame 之后调用
    void draw();

private:
    EditorWindow() = default;
    bool  mOpen     = false;
    bool  mClosing  = false; // 正在播放关闭淡出（isOpen() 仍为 true；结束后 finalizeClose）
    bool  mFlushClosePending = false; // 动画关闭时若物品栏模态弹窗仍开着：再绘制一帧让 NbtTreeView/inv::draw 关闭弹窗，再真正关闭
    bool  mOpening  = false; // setOpen(true) 后首帧：初始化打开动画起点（mOpenTime / mPageFade）
    float mOpenTime = 0.0f;  // 打开时刻（窗口淡入动画用）
    float mResumeT  = 0.0f;  // 关闭淡出中途被取消时，从当前淡出进度平滑淡回（0=无）
    std::chrono::steady_clock::time_point mCloseStart{}; // 关闭淡出起点（setOpen(false) 时记录）
    smooth::ScrollState mMainScroll; // 主窗口内容平滑滚动（设置/关于等页面）
    bool mMapCanvasHovered = false;  // 本帧鼠标是否在地图画布上（地图滚轮只缩放，不滚主窗口）
    bool mMainVisiblePrev  = false;  // 上一帧主窗口是否可见（折叠瞬间做一次弹窗/物品栏收尾）

    // ---- 页面与导航 ----
    int          mPage         = 0;    // 当前页面（0..kPageCount-1；-1 = 主窗口无页签）
    float        mPageFade     = 1.0f; // 页面切换淡入进度 0→1
    int          mLastNavStyle = -1;   // 用于检测导航栏样式切换
    bool         mPillInit     = false;
    float        mPillX        = 0.0f; // 胶囊导航：当前高亮胶囊显示位置（滑动动画）
    float        mPillW        = 0.0f;
    float        mPillHoldT[TabManager::kMaxPages] = {}; // 胶囊导航：按住某项时的放大动画进度（0→1）
    TabManager   mTabs;
    bool         mTabsInited   = false;

    void ensureTabs();
    TabManager::Style tabStyle() const;
    void syncTabsSettings();
    void syncActivePage();
    void drawNavBar();
    void drawPillNav();
    void drawPage();
    void drawPageContent(int page);
    void drawPageFadeOverlay(float topX, float topY);
    void drawCloseOverlay(float alpha, ImVec2 mainPos, ImVec2 mainSize);
    void finalizeClose(); // 结束关闭：清状态、恢复鼠标 / 快捷键捕获（淡出完成或立即关闭时调用）

    void drawMapTab();
    void drawInspectorTab();
    void drawSettingsTab();
    void drawAboutTab();
};

} // namespace bedieditor
