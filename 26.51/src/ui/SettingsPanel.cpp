#include "ui/SettingsPanel.h"

#include "ui/UiHints.h"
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
    UiTheme&    theme   = UiTheme::getInstance();
    UiSettings& s       = theme.settings();
    bool        changed = false;

    char const* const intro = "修改即时生效，并自动保存到 mods/BediEditor/ui.json（换世界/重启后保留）。";
    if (hints::inlineDesc()) ImGui::TextDisabled("%s", intro);

    // ---- 外观模式 ----
    char const* const modeDesc = "深色适合夜晚/暗色场景；浅色适合白天与截图展示。切换时整套配色平滑渐变（可在「界面动画」里关闭）。";
    hints::section("外观模式", modeDesc);
    if (optionButton("深色模式", "modeDark", s.dark)) {
        s.dark  = true;
        changed = true;
    }
    hints::tipLast(modeDesc);
    ImGui::SameLine();
    if (optionButton("浅色模式", "modeLight", !s.dark)) {
        s.dark  = false;
        changed = true;
    }
    hints::tipLast(modeDesc);
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", modeDesc);
    }

    // ---- 主题颜色 ----
    char const* const accentDesc =
        "预设 8 色 + 自定义取色；主题色用于：标题栏、顶部导航、当前页签、按钮高亮、复选框/滑块、滚动条、NBT 选中行等。";
    hints::section("主题颜色", accentDesc);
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
        if (hovered) hints::tooltipf("%s（点击设为当前主题色）", UiTheme::accentPresetName(i));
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
    hints::tipLast("点击色块打开取色器；改动后自动切到「自定义」");
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("点击色块打开取色器；改动后自动切到「自定义」");
    }
    ImGui::ColorButton("##accentPreview", theme.accent(), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(80.0f, 20.0f));
    hints::tipLast(accentDesc);
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", accentDesc);
    }

    // ---- 顶部导航栏 ----
    char const* const navDesc =
        "两种样式均支持点击或按住鼠标左右拖动切换页面；切换后当前页保持不变。"
        "胶囊导航：圆角轨道 + 主题色胶囊高亮（切页时高亮胶囊滑动，类似现代设置页）；经典页签：原 TabBar 风格（圆角上沿 + 主题色上划线）。";
    hints::section("顶部导航栏", navDesc);
    if (optionButton("胶囊导航", "navPill", s.navStyle == UiTheme::kNavStylePill)) {
        s.navStyle = UiTheme::kNavStylePill;
        changed    = true;
    }
    hints::tipLast(navDesc);
    ImGui::SameLine();
    if (optionButton("经典页签", "navClassic", s.navStyle == UiTheme::kNavStyleClassic)) {
        s.navStyle = UiTheme::kNavStyleClassic;
        changed    = true;
    }
    hints::tipLast(navDesc);
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("两种样式均支持点击或按住鼠标左右拖动切换页面；切换后当前页保持不变");
        ImGui::TextDisabled("胶囊导航：圆角轨道 + 主题色胶囊高亮（切页时高亮胶囊滑动，类似现代设置页）；经典页签：原 TabBar 风格（圆角上沿 + 主题色上划线）。");
    }

    // ---- 字体大小 ----
    char const* const fontDesc = "范围 14–24 px（默认 18）；松开滑块后重建字体图集，拖动时先缩放预览。全部界面同步缩放。";
    hints::section("字体大小", fontDesc);
    int fs = static_cast<int>(std::lround(std::clamp(s.fontSize, static_cast<float>(UiTheme::kMinFontSize), static_cast<float>(UiTheme::kMaxFontSize))));
    ImGui::SetNextItemWidth(240.0f);
    if (ImGui::SliderInt("##fontSize", &fs, UiTheme::kMinFontSize, UiTheme::kMaxFontSize, "%d px")) {
        s.fontSize = static_cast<float>(fs);
        changed    = true;
    }
    hints::tipLast(fontDesc);
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("范围 %d–%d px（默认 18）；松开滑块后重建字体图集，拖动时先缩放预览", UiTheme::kMinFontSize, UiTheme::kMaxFontSize);
    }

    // ---- 背景不透明度 ----
    char const* const opDesc =
        "仅影响编辑器窗口 / 面板 / 弹窗 / 标题栏背景；地图与提示条保持不透明，避免看不清。";
    hints::section("背景不透明度", opDesc);
    int op = static_cast<int>(std::lround(s.bgOpacity * 100.0f));
    ImGui::SetNextItemWidth(240.0f);
    if (ImGui::SliderInt("##bgOpacity", &op, 30, 100, "%d%%")) {
        s.bgOpacity = static_cast<float>(op) / 100.0f;
        changed     = true;
    }
    hints::tipLast(opDesc);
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
    if (hints::inlineDesc()) ImGui::TextDisabled("%s", opDesc);

    // ---- 页面描述与提示 ----
    char const* const descDesc =
        "保留文字描述：各页控件旁直接显示说明（原样式）；精简为悬停提示：隐藏页面上的说明文字，改为鼠标悬停相关控件或 “(?)” 图标时显示提示。"
        "「提示框背景不透明度」只影响悬停提示框（tooltip），不影响右键菜单 / 弹窗。";
    hints::section("页面描述与提示", descDesc);
    if (optionButton("保留文字描述", "descInline", s.descMode == UiTheme::kDescModeInline)) {
        s.descMode = UiTheme::kDescModeInline;
        changed    = true;
    }
    hints::tipLast(descDesc);
    ImGui::SameLine();
    if (optionButton("精简为悬停提示", "descCompact", s.descMode == UiTheme::kDescModeCompact)) {
        s.descMode = UiTheme::kDescModeCompact;
        changed    = true;
    }
    hints::tipLast(descDesc);
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("保留=控件旁显示说明；精简=隐藏说明文字，悬停控件或 “(?)” 查看");
    }

    {
        int tp = static_cast<int>(std::lround(s.tooltipOpacity * 100.0f));
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::SliderInt("##tooltipOpacity", &tp, 30, 100, "%d%%")) {
            s.tooltipOpacity = static_cast<float>(tp) / 100.0f;
            changed          = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("提示框背景不透明度");
        hints::tipLast("鼠标悬停提示文字（tooltip）的背景不透明度；30%–100%，默认 96%");
        if (hints::inlineDesc()) {
            ImGui::SameLine();
            ImGui::TextDisabled("（默认 96%%；只影响悬停提示框，不影响右键菜单/弹窗）");
        }
    }

    // ---- 布局 ----
    char const* const layoutDesc =
        "群系列表高度：也可在「群系」页直接拖动列表下方的分隔条调整（80–600 px）；这里与拖动同步，并随设置保存。";
    hints::section("布局", layoutDesc);
    {
        int bh = static_cast<int>(std::lround(std::clamp(s.biomeListHeight, UiTheme::kMinBiomeListHeight, UiTheme::kMaxBiomeListHeight)));
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::SliderInt("##biomeListHeight", &bh, static_cast<int>(UiTheme::kMinBiomeListHeight), static_cast<int>(UiTheme::kMaxBiomeListHeight), "%d px")) {
            s.biomeListHeight = static_cast<float>(bh);
            changed           = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("群系列表高度");
        hints::tipLast(layoutDesc);
    }
    if (hints::inlineDesc()) ImGui::TextDisabled("%s", layoutDesc);

    // ---- 界面动画 ----
    char const* const animDesc =
        "关闭总开关后全部动画立即关闭；总开关开启时可逐项切换。关闭某项后对应效果立即到位/静止，不影响功能。";
    hints::section("界面动画", animDesc);
    if (ImGui::Checkbox("启用界面动画（总开关）", &s.animations)) changed = true;
    hints::tipLast(animDesc);
    ImGui::SameLine();
    if (ImGui::SmallButton("全部开启")) {
        s.animations = true;
        s.animTheme = s.animPage = s.animNav = s.animMap = s.animMarch = s.animBlink = s.animScroll = true;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("全部关闭")) {
        s.animTheme = s.animPage = s.animNav = s.animMap = s.animMarch = s.animBlink = s.animScroll = false;
        changed = true;
    }
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("主题渐变 · 页面淡入 · 导航胶囊滑动 · 窗口淡入 · 地图平滑缩放/跟随 · 选框流动虚线 · 「已修改」闪烁提示 · NBT 树平滑滚动");
    }
    {
        bool const master = s.animations;
        struct AnimItem {
            char const* label;
            char const* hint;
            bool*       value;
        };
        AnimItem const items[] = {
            {"主题 / 主题色渐变", "深/浅色、主题色、背景不透明度变化时整套配色约 0.25s 平滑过渡", &s.animTheme},
            {"页面 / 窗口淡入", "切换页面时内容区约 0.18s 淡入；打开编辑器窗口时淡入", &s.animPage},
            {"导航胶囊滑动", "切换页面时高亮胶囊滑动到新位置", &s.animNav},
            {"地图平滑缩放 / 跟随", "滚轮以鼠标为锚点平滑缩放；跟随玩家时平滑移动", &s.animMap},
            {"选框流动虚线", "地图选区虚线流动；关闭后虚线静止", &s.animMarch},
            {"「已修改」闪烁提示", "NBT 编辑未写入提示闪烁；关闭后常亮", &s.animBlink},
            {"NBT 树平滑滚动", "NBT 树形编辑界面滚轮滚动带缓动；关闭后直接滚动", &s.animScroll},
        };
        if (!master) ImGui::BeginDisabled();
        int idx = 0;
        for (auto const& it : items) {
            if (idx > 0 && (idx % 2) == 0) ImGui::NewLine();
            else if (idx > 0) ImGui::SameLine(0.0f, 18.0f);
            ImGui::PushID(idx);
            if (ImGui::Checkbox(it.label, it.value)) changed = true;
            hints::tipLast(it.hint);
            ImGui::PopID();
            ++idx;
        }
        if (!master) ImGui::EndDisabled();
    }

    // ---- 预览 ----
    ImGui::SeparatorText("预览");
    ImGui::BeginChild("##themePreview", ImVec2(0.0f, 104.0f), ImGuiChildFlags_Borders);
    ImGui::Text("预览文字：BediEditor 世界编辑器 · 中文 Aa 123 · 当前 %d px", fs);
    ImGui::Button("普通按钮");
    hints::tipLast("将鼠标悬停在带说明的控件或 “(?)” 上，即可看到提示（提示框背景不透明度可调）");
    ImGui::SameLine();
    UiTheme::pushAccentButton();
    ImGui::Button("主题色按钮");
    UiTheme::popAccentButton();
    hints::tipLast("主题色按钮：使用当前主题色填充，文字自动取对比色");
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
    hints::tipLast("默认：深色 · 靛蓝 · 胶囊导航 · 精简描述 · 18 px · 背景 94% · 提示框 96% · 群系列表 180 px · 动画全开");
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("默认：深色 · 靛蓝 · 胶囊导航 · 精简描述 · 18 px · 背景 94%% · 提示框 96%% · 动画全开");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("关于界面设置")) {
        ImGui::OpenPopup("##settingsHelp");
    }
    hints::tipLast(intro);
    if (ImGui::BeginPopup("##settingsHelp")) {
        ImGui::PushTextWrapPos(480.0f);
        ImGui::TextUnformatted(
            "设置保存在 mods/BediEditor/ui.json；退出世界不会重置。"
            "字体大小通过重建微软雅黑字体图集实现（14–24 px），全部界面同步缩放；"
            "主题色影响标题栏/顶部导航/当前页签/按钮高亮/复选框/滑块/NBT 选中行等；"
            "深/浅色与主题色切换、页面切换、导航胶囊滑动、地图缩放/跟随、选框流动、闪烁提示、NBT 树滚动均可在「界面动画」里逐项开关；"
            "「页面描述与提示」可切换“保留文字描述 / 精简为悬停提示”，并单独调整提示框背景不透明度；"
            "群系列表高度可在「群系」页拖动分隔条或在本页「布局」里调整。"
        );
        ImGui::PopTextWrapPos();
        ImGui::EndPopup();
    }

    if (changed) theme.commit();
}

} // namespace bedieditor
