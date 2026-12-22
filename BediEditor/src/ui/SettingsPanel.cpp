#include "ui/SettingsPanel.h"

#include "ui/UiTheme.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bedieditor {

namespace {

ImU32 toU32(ImVec4 const& c) { return ImGui::ColorConvertFloat4ToU32(c); }

// 选中态按钮：当前项用主题色底 + 自动对比文字
bool optionButton(char const* label, char const* id, bool active) {
    ImGui::PushID(id);
    if (active) UiTheme::pushAccentButton();
    bool const clicked = ImGui::Button(label);
    if (active) UiTheme::popAccentButton();
    ImGui::PopID();
    return clicked;
}

} // namespace

SettingsPanel& SettingsPanel::getInstance() {
    static SettingsPanel instance;
    return instance;
}

void SettingsPanel::draw() {
    UiTheme&    theme = UiTheme::getInstance();
    UiSettings& s     = theme.settings();
    bool        changed = false;

    ImGui::TextDisabled("修改即时生效，并自动保存到 mods/BediEditor/ui.json（换世界/重启后保留）。");
    ImGui::SeparatorText("外观模式");

    if (optionButton("深色模式", "modeDark", s.dark)) {
        s.dark  = true;
        changed = true;
    }
    ImGui::SameLine();
    if (optionButton("浅色模式", "modeLight", !s.dark)) {
        s.dark  = false;
        changed = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("深色适合夜晚/暗色场景；浅色适合白天与截图展示。");

    // ---- 主题颜色 ----
    ImGui::SeparatorText("主题颜色");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("预设：");
    for (int i = 0; i < UiTheme::kAccentPresetCount; ++i) {
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::PushID(i);
        ImVec2 const sz(28.0f, 28.0f);
        bool const   clicked = ImGui::InvisibleButton("##accent", sz);
        bool const   hovered = ImGui::IsItemHovered();
        ImVec2 const p0      = ImGui::GetItemRectMin();
        ImVec2 const p1      = ImGui::GetItemRectMax();
        ImDrawList*  dl      = ImGui::GetWindowDrawList();
        ImVec4 const col     = UiTheme::accentPresetColor(i);
        dl->AddRectFilled(p0, p1, toU32(col), 6.0f);
        bool const selected = (s.accentIdx == i);
        if (selected || hovered) {
            ImVec4 const contrast = theme.dark() ? ImVec4(1, 1, 1, 1) : ImVec4(0.08f, 0.09f, 0.11f, 1);
            dl->AddRect(p0, p1, toU32(contrast), 6.0f, 0, selected ? 2.6f : 1.6f);
        }
        if (selected) {
            ImVec4 const contrast = theme.dark() ? ImVec4(1, 1, 1, 1) : ImVec4(0.08f, 0.09f, 0.11f, 1);
            dl->AddCircleFilled(ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), 4.0f, toU32(contrast));
        }
        if (hovered) ImGui::SetTooltip("%s", UiTheme::accentPresetName(i));
        if (clicked) {
            s.accentIdx = i;
            changed     = true;
        }
        ImGui::PopID();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("当前：%s", UiTheme::accentPresetName(s.accentIdx));

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("自定义：");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(170.0f);
    if (ImGui::ColorEdit3("##customAccent", s.accentRgb, ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_AlphaPreviewHalf)) {
        s.accentIdx = UiTheme::kCustomAccentIndex;
        changed     = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("点击色块打开取色器；改动后自动切到「自定义」");
    ImGui::ColorButton("##accentPreview", theme.accent(), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(80.0f, 20.0f));
    ImGui::SameLine();
    ImGui::TextDisabled("主题色用于：标题栏、当前页签、按钮高亮、复选框/滑块、选中行、旧版状态强调色等");

    // ---- 顶部导航栏 ----
    ImGui::SeparatorText("顶部导航栏");
    if (optionButton("胶囊导航", "navPill", s.navStyle == UiTheme::kNavStylePill)) {
        s.navStyle = UiTheme::kNavStylePill;
        changed    = true;
    }
    ImGui::SameLine();
    if (optionButton("经典页签", "navClassic", s.navStyle == UiTheme::kNavStyleClassic)) {
        s.navStyle = UiTheme::kNavStyleClassic;
        changed    = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("两种样式均支持点击或按住鼠标左右拖动切换页面；切换后当前页保持不变");
    ImGui::TextDisabled("胶囊导航：圆角轨道 + 主题色胶囊高亮（切页时高亮胶囊滑动，类似现代设置页）；经典页签：原 TabBar 风格（圆角上沿 + 主题色上划线）。");

    // ---- 字体大小 ----
    ImGui::SeparatorText("字体大小");
    int fs = static_cast<int>(std::lround(std::clamp(s.fontSize, static_cast<float>(UiTheme::kMinFontSize), static_cast<float>(UiTheme::kMaxFontSize))));
    ImGui::SetNextItemWidth(240.0f);
    if (ImGui::SliderInt("##fontSize", &fs, UiTheme::kMinFontSize, UiTheme::kMaxFontSize, "%d px")) {
        s.fontSize = static_cast<float>(fs);
        changed    = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("范围 %d–%d px（默认 18）；松开滑块后重建字体图集，拖动时先缩放预览", UiTheme::kMinFontSize, UiTheme::kMaxFontSize);

    // ---- 背景不透明度 ----
    ImGui::SeparatorText("背景不透明度");
    int op = static_cast<int>(std::lround(s.bgOpacity * 100.0f));
    ImGui::SetNextItemWidth(240.0f);
    if (ImGui::SliderInt("##bgOpacity", &op, 30, 100, "%d%%")) {
        s.bgOpacity = static_cast<float>(op) / 100.0f;
        changed     = true;
    }
    ImGui::SameLine();
    {
        bool firstPct = true;
        for (int const pct : {100, 94, 85, 70, 50}) {
            if (!firstPct) ImGui::SameLine();
            firstPct = false;
            ImGui::PushID(pct);
            char label[16];
            std::snprintf(label, sizeof(label), "%d%%", pct);
            if (optionButton(label, "opq", std::abs(op - pct) < 1)) {
                s.bgOpacity = static_cast<float>(pct) / 100.0f;
                changed     = true;
            }
            ImGui::PopID();
        }
    }
    ImGui::TextDisabled("仅影响编辑器窗口 / 面板 / 弹窗 / 标题栏背景；地图与提示条保持不透明，避免看不清。");

    // ---- 界面动画 ----
    ImGui::SeparatorText("界面动画");
    if (ImGui::Checkbox("启用界面动画", &s.animations)) changed = true;
    ImGui::SameLine();
    ImGui::TextDisabled("主题渐变 · 页面淡入 · 导航胶囊滑动 · 窗口淡入 · 地图平滑缩放/跟随 · 选框流动虚线 · 「已修改」闪烁提示");
    ImGui::TextDisabled("关闭后：主题/页面立即切换、胶囊直接到位、窗口/选框不再淡入或流动、滚轮缩放与跟随立即到位；不影响功能。");

    // ---- 预览 ----
    ImGui::SeparatorText("预览");
    ImGui::BeginChild("##themePreview", ImVec2(0.0f, 104.0f), ImGuiChildFlags_Borders);
    ImGui::Text("预览文字：BediEditor 世界编辑器 · 中文 Aa 123 · 当前 %d px", fs);
    ImGui::Button("普通按钮");
    ImGui::SameLine();
    UiTheme::pushAccentButton();
    ImGui::Button("主题色按钮");
    UiTheme::popAccentButton();
    ImGui::SameLine();
    ImGui::BeginDisabled();
    ImGui::Button("禁用按钮");
    ImGui::EndDisabled();
    ImGui::SameLine();
    static bool demoCheck = true;
    ImGui::Checkbox("复选框", &demoCheck);
    ImGui::SameLine();
    static float demoVal = 0.62f;
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderFloat("##demo", &demoVal, 0.0f, 1.0f, "%.0f%%");
    ImGui::SameLine();
    ImGui::ProgressBar(demoVal, ImVec2(120.0f, 0.0f), "62%");
    ImGui::EndChild();

    ImGui::Separator();
    if (ImGui::Button("恢复默认设置")) {
        theme.resetDefaults();
        changed = false;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("默认：深色 · 靛蓝 · 胶囊导航 · 18 px · 不透明度 94%% · 动画开启");
    ImGui::SameLine();
    if (ImGui::SmallButton("关于界面设置")) {
        ImGui::OpenPopup("##settingsHelp");
    }
    if (ImGui::BeginPopup("##settingsHelp")) {
        ImGui::PushTextWrapPos(460.0f);
        ImGui::TextUnformatted(
            "设置保存在 mods/BediEditor/ui.json；退出世界不会重置。"
            "字体大小通过重建微软雅黑字体图集实现（14–24 px），字号改变时地图悬停信息、NBT 树等全部界面同步缩放；"
            "主题色同时影响标题栏/顶部导航/当前页签/按钮高亮/复选框/滑块/NBT 选中行等；"
            "深/浅色与主题色切换带约 0.25s 的平滑渐变；"
            "背景不透明度作用于窗口、面板、弹窗与标题栏；"
            "顶部导航栏可选胶囊导航或经典页签，均支持点击/按住拖动切页，页面切换带淡入；"
            "界面动画开关控制主题渐变、页面淡入、导航胶囊滑动、窗口淡入、地图平滑缩放/跟随、选框虚线流动与「已修改」闪烁。"
        );
        ImGui::PopTextWrapPos();
        ImGui::EndPopup();
    }

    if (changed) theme.commit();
}

} // namespace bedieditor
