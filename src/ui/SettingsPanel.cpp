#include "ui/SettingsPanel.h"

#include "diag/Log.h"
#include "helper/InputHandler.h"
#include "ui/UiHints.h"
#include "ui/EditorWindow.h"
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
        "两种样式均支持点击切换页面，切换后当前页保持不变。"
        "胶囊导航：圆角轨道 + 主题色胶囊高亮（切页时高亮胶囊滑动），保持原行为：支持按住左右拖动切换页面，不支持拖动排序 / 分离窗口。"
        "经典页签：原 TabBar 风格（圆角上沿 + 主题色上划线），支持浏览器式操作——按住页签左右拖动调整顺序；"
        "把页签拖到主窗口外松开 → 新窗口打开；把新窗口的页签或标题栏拖回主窗口 → 合并；切到胶囊导航时独立窗口会自动合并回来。";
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
    ImGui::SameLine();
    if (ImGui::Button("重置导航栏布局")) EditorWindow::getInstance().resetTabLayout();
    hints::tipLast("恢复原始页签顺序（地图 方块信息 实体 玩家 结构 区块 群系 设置 关于）、把所有独立窗口合并回主窗口、并回到地图页；同时清除已保存的页签布局。不小心把页签拖出/弄丢时点这里即可恢复。");
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("胶囊导航：点击或按住拖动切换页面（不排序 / 不分离）；经典页签：点击切换 + 拖动排序 / 拖出为新窗口 / 拖回合并");
        ImGui::TextDisabled("经典页签支持浏览器式操作：按住页签左右拖动调整顺序；拖出主窗口 → 新窗口；把新窗口的页签或标题栏拖回主窗口 → 合并（均带动画）；切到胶囊导航会自动合并所有独立窗口。");
        ImGui::TextDisabled("「重置导航栏布局」：恢复原始顺序、合并所有独立窗口、回到地图页，并清除保存的页签布局。");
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
        "群系列表高度与 HSA 读取列表高度：也可在「群系」页 / 「区块」页直接拖动列表下方的分隔条调整（80–600 px；HSA 列表默认 200 px）；这里与拖动同步，并随设置保存。";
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
    {
        int hh = static_cast<int>(std::lround(std::clamp(s.hsaListHeight, UiTheme::kMinHsaListHeight, UiTheme::kMaxHsaListHeight)));
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::SliderInt("##hsaListHeight", &hh, static_cast<int>(UiTheme::kMinHsaListHeight), static_cast<int>(UiTheme::kMaxHsaListHeight), "%d px")) {
            s.hsaListHeight = static_cast<float>(hh);
            changed         = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("HSA 列表高度");
        hints::tipLast("HSA 读取结果列表高度（默认 200 px，80–600）；也可在「区块」页拖动 HSA 列表下方分隔条调整，并随设置保存。");
    }
    if (hints::inlineDesc()) ImGui::TextDisabled("%s", layoutDesc);

    // ---- 地图操作 ----
    char const* const mapCtrlDesc =
        "仅影响地图画布内的鼠标操作，其他页面按钮不变。默认：左键拖动平移地图、右键点选/框选/移动选区；"
        "开启互换后：左键点选/框选/移动选区，右键拖动平移地图（Ctrl / Shift / Alt 组合键不变）。"
        "选区移动：按住 Ctrl+Shift 或 Ctrl+Alt，在选择键（默认右键）按住选区内部或轮廓拖动即可整体平移选区，不改变形状；"
        "悬停/拖动时选区边框会加粗发光并带动画。";
    hints::section("地图操作", mapCtrlDesc);
    if (ImGui::Checkbox("左右键功能互换（仅地图内）", &s.swapMapButtons)) changed = true;
    hints::tipLast(mapCtrlDesc);
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("开：左键=选区 / 右键=平移；关：左键=平移 / 右键=选区（仅地图内生效）");
    }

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
        ImGui::TextDisabled("主题渐变 · 页面淡入 · 导航胶囊滑动 · 页签拖动滑动 · 窗口淡入与分离/合并 · 地图平滑缩放/跟随 · 选框流动虚线 · 「已修改」闪烁提示 · NBT 树平滑滚动");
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
            {"页面 / 窗口淡入", "切换页面时内容区约 0.18s 淡入；打开编辑器窗口时淡入；经典页签拖出/合并独立窗口时的窗口动画", &s.animPage},
            {"导航胶囊滑动 / 页签滑动", "切换页面时高亮胶囊滑动到新位置、胶囊导航按住某项时轻微放大；经典页签拖动排序/让位/落位时的滑动与提示条", &s.animNav},
            {"地图平滑缩放 / 跟随", "滚轮以鼠标为锚点平滑缩放；跟随玩家时平滑移动", &s.animMap},
            {"选框流动虚线", "地图选区虚线流动；关闭后虚线静止；选区可移动/拖动时的边框加粗发光动画也由它控制", &s.animMarch},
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

    // ---- 编辑器快捷键 ----
    {
        char const* const keyDesc =
            "打开 / 关闭编辑器的按键（默认 M）；Esc 固定可关闭编辑器。点「更改快捷键」后按下新按键（字母、数字、F1–F12、方向键、符号等均可；"
            "Ctrl/Shift/Alt 等修饰键会被忽略；Esc 取消捕获）。保存到 ui.json 的 editorKey，重启后保留。";
        hints::section("编辑器快捷键", keyDesc);
        int const cap = InputHandler::takeCapturedKey();
        if (cap != 0) {
            s.editorKey = cap;
            changed     = true;
            diag::log("Settings: editor toggle key -> 0x%02X (%s)", cap, InputHandler::keyDisplayName(cap).c_str());
        }
        bool const capturing = InputHandler::isCapturingKey();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("打开/关闭编辑器：");
        ImGui::SameLine();
        if (capturing) {
            ImGui::TextColored(theme.accent(), "请按下新按键…（Esc 取消）");
        } else {
            ImGui::TextColored(theme.accent(), "%s", InputHandler::keyDisplayName(s.editorKey).c_str());
        }
        ImGui::SameLine();
        if (!capturing) {
            if (ImGui::Button("更改快捷键")) InputHandler::beginKeyCapture();
            hints::tipLast(keyDesc);
        } else {
            if (ImGui::Button("取消捕获")) InputHandler::cancelKeyCapture();
        }
        ImGui::SameLine();
        if (ImGui::Button("恢复默认 M")) {
            s.editorKey = 0x4D;
            InputHandler::cancelKeyCapture();
            changed = true;
        }
        hints::tipLast("恢复默认快捷键 M（0x4D）");
        if (hints::inlineDesc()) ImGui::TextDisabled("%s", keyDesc);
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
    hints::tipLast("默认：深色 · 靛蓝 · 胶囊导航 · 精简描述 · 18 px · 背景 94% · 提示框 96% · 群系列表 180 px · 动画全开 · 快捷键 M · NBT 中文注解开");
    if (hints::inlineDesc()) {
        ImGui::SameLine();
        ImGui::TextDisabled("默认：深色 · 靛蓝 · 胶囊导航 · 精简描述 · 18 px · 背景 94%% · 提示框 96%% · 动画全开 · 快捷键 M · NBT 中文注解开");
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
            "深/浅色与主题色切换、页面切换、导航胶囊滑动与按住放大、页签拖动/分离合并、地图缩放/跟随、选框流动与选区移动加粗动画、闪烁提示、NBT 树滚动均可在「界面动画」里逐项开关；"
            "导航栏布局可在「顶部导航栏」点「重置导航栏布局」恢复原始顺序并合并所有独立窗口；"
            "地图内左右键可在「地图操作」里互换（仅地图内）：选区移动 = Ctrl+Shift 或 Ctrl+Alt + 选择键按住选区拖动；"

            "「页面描述与提示」可切换“保留文字描述 / 精简为悬停提示”，并单独调整提示框背景不透明度；"
            "群系列表高度可在「群系」页拖动分隔条或在本页「布局」里调整；经典页签的排序与独立窗口位置/大小会随 ui.json 持久化；"
            "「编辑器快捷键」可把打开/关闭编辑器的按键从默认 M 改成其它键（Esc 始终可关闭）；"
            "NBT 树标签旁的中文注解参考 Minecraft Wiki《基岩版存档格式》（实体 / 方块实体 / 物品格式），可在 NBT 工具栏用「中文注解」开关。"
        );
        ImGui::PopTextWrapPos();
        ImGui::EndPopup();
    }

    if (changed) theme.commit();
}

} // namespace bedieditor
