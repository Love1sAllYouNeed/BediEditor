#pragma once

namespace bedieditor {

// 编辑器主窗口：页签式 ImGui 窗口（地图 / 方块信息 / 关于）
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

    void drawMapTab();
    void drawInspectorTab();
    void drawSettingsTab();
    void drawAboutTab();
};

} // namespace bedieditor
