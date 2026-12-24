#pragma once

#include "ui/TabManager.h"

namespace bedieditor {

// 编辑器主窗口：顶部导航（经典页签 / 胶囊导航）+ 页面（地图 / 方块信息 / 实体 / 玩家 /
// 结构 / 区块 / 群系 / 设置 / 关于）。页面切换带淡入动画，主题切换由 UiTheme 做平滑渐变。
// 经典页签由 TabManager 管理：可拖动排序、拖出主窗口成为独立窗口、再拖回合并（均带动画）；
// 胶囊导航不支持拖动排序/分离（切到胶囊导航时会自动把所有独立窗口合并回来）。
class EditorWindow {
public:
    static EditorWindow& getInstance();

    void setOpen(bool open);
    bool isOpen() const { return mOpen; }
    // 重置导航栏布局：恢复原始页签顺序、合并所有独立窗口、回到地图页（设置页「重置导航栏布局」按钮调用）
    void resetTabLayout();

    // 由 DX11Hook 每帧在 NewFrame 之后调用
    void draw();

private:
    EditorWindow() = default;
    bool  mOpen     = false;
    float mOpenTime = 0.0f; // 打开时刻（窗口淡入动画用）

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

    void drawMapTab();
    void drawInspectorTab();
    void drawSettingsTab();
    void drawAboutTab();
};

} // namespace bedieditor
