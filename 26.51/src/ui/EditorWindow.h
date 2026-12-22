#pragma once

namespace bedieditor {

// 编辑器主窗口：顶部导航（经典页签 / 胶囊导航，可点击或按住拖动切换）+ 页面（地图 / 方块信息 / 实体 / 玩家 /
// 结构 / 区块 / 群系 / 设置 / 关于）。页面切换带淡入动画，主题切换由 UiTheme 做平滑渐变。
class EditorWindow {
public:
    static EditorWindow& getInstance();

    void setOpen(bool open);
    bool isOpen() const { return mOpen; }

    // 由 DX11Hook 每帧在 NewFrame 之后调用
    void draw();

private:
    EditorWindow() = default;
    bool  mOpen     = false;
    float mOpenTime = 0.0f; // 打开时刻（窗口淡入动画用）

    // ---- 页面与导航 ----
    int   mPage         = 0;    // 当前页面（0..kPageCount-1）
    float mPageFade     = 1.0f; // 页面切换淡入进度 0→1
    int   mLastNavStyle = -1;   // 用于检测导航栏样式切换
    bool  mPillInit     = false;
    float mPillX        = 0.0f; // 胶囊导航：当前高亮胶囊显示位置（滑动动画）
    float mPillW        = 0.0f;

    void setPage(int page);
    void drawNavBar();
    void drawPillNav();
    void drawClassicNav();
    void drawPage();
    void drawPageFadeOverlay(float topX, float topY);

    void drawMapTab();
    void drawInspectorTab();
    void drawSettingsTab();
    void drawAboutTab();
};

} // namespace bedieditor
