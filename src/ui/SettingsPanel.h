#pragma once

namespace bedieditor {

// 「设置」页签：字体大小 / 深色·浅色模式 / 主题颜色 / 背景不透明度 / 地图光标（大小 + 实时预览）/
// 界面动画（即时生效并保存到 ui.json）；按钮与说明在窄窗口下自动换行
class SettingsPanel {
public:
    static SettingsPanel& getInstance();
    void                  draw();

private:
    SettingsPanel() = default;
};

} // namespace bedieditor
