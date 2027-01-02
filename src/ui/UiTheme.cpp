#include "ui/UiTheme.h"

#include "diag/Log.h"

#include <ll/api/mod/NativeMod.h>

#include <backends/imgui_impl_dx11.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace bedieditor {

namespace {

struct AccentPreset {
    char const* name;
    float       r, g, b;
};

constexpr AccentPreset kAccents[UiTheme::kAccentPresetCount] = {
    {"靛蓝", 0.26f, 0.62f, 0.96f},
    {"青碧", 0.13f, 0.76f, 0.78f},
    {"翠绿", 0.26f, 0.78f, 0.47f},
    {"紫罗兰", 0.63f, 0.47f, 0.96f},
    {"樱粉", 0.95f, 0.42f, 0.62f},
    {"暖橙", 0.98f, 0.60f, 0.22f},
    {"绯红", 0.92f, 0.32f, 0.34f},
    {"鎏金", 0.94f, 0.79f, 0.30f},
};

ImVec4 mix4(ImVec4 a, ImVec4 b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

ImVec4 withA(ImVec4 c, float a) {
    c.w = a;
    return c;
}

float luminance(ImVec4 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

std::string readAllText(std::filesystem::path const& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

} // namespace

UiTheme& UiTheme::getInstance() {
    static UiTheme instance;
    return instance;
}

char const* UiTheme::accentPresetName(int index) {
    if (index < 0 || index >= kAccentPresetCount) return "自定义";
    return kAccents[index].name;
}

ImVec4 UiTheme::accentPresetColor(int index) {
    if (index < 0 || index >= kAccentPresetCount) return ImVec4(0.26f, 0.62f, 0.96f, 1.0f);
    return ImVec4(kAccents[index].r, kAccents[index].g, kAccents[index].b, 1.0f);
}

std::string UiTheme::configPath() const {
    auto mod = ll::mod::NativeMod::current();
    if (!mod) return {};
    return (mod->getModDir() / "ui.json").string();
}

void UiTheme::clampSettings() {
    mSettings.fontSize = std::clamp(mSettings.fontSize, static_cast<float>(kMinFontSize), static_cast<float>(kMaxFontSize));
    mSettings.bgOpacity = std::clamp(mSettings.bgOpacity, 0.30f, 1.00f);
    if (mSettings.accentIdx < 0) mSettings.accentIdx = kCustomAccentIndex;
    if (mSettings.accentIdx > kCustomAccentIndex) mSettings.accentIdx = kCustomAccentIndex;
    for (int i = 0; i < 3; ++i) {
        mSettings.accentRgb[i] = std::clamp(mSettings.accentRgb[i], 0.0f, 1.0f);
    }
    mSettings.navStyle = std::clamp(mSettings.navStyle, 0, 1);
    mSettings.descMode = std::clamp(mSettings.descMode, 0, 1);
    mSettings.tooltipOpacity = std::clamp(mSettings.tooltipOpacity, 0.30f, 1.00f);
    mSettings.biomeListHeight = std::clamp(mSettings.biomeListHeight, kMinBiomeListHeight, kMaxBiomeListHeight);
    mSettings.hsaListHeight = std::clamp(mSettings.hsaListHeight, kMinHsaListHeight, kMaxHsaListHeight);
    if (!std::isfinite(mSettings.invTagHeight)) mSettings.invTagHeight = kDefaultInvTagHeight;
    mSettings.invTagHeight = std::clamp(mSettings.invTagHeight, kMinInvTagHeight, kMaxInvTagHeight);
    if (!std::isfinite(mSettings.cursorScale)) mSettings.cursorScale = kDefaultCursorScale;
    mSettings.cursorScale = std::clamp(mSettings.cursorScale, kMinCursorScale, kMaxCursorScale);
    if (!std::isfinite(mSettings.defaultCursorScale)) mSettings.defaultCursorScale = kDefaultDefaultCursorScale;
    mSettings.defaultCursorScale = std::clamp(mSettings.defaultCursorScale, kMinDefaultCursorScale, kMaxDefaultCursorScale);
    // 快捷键合法性：1..254 且不能是 Esc（Esc 固定用于关闭编辑器 / 取消捕获）
    if (mSettings.editorKey <= 0 || mSettings.editorKey >= 0xFF || mSettings.editorKey == 0x1B) {
        mSettings.editorKey = 0x4D;
    }
    if (mSettings.winGeomSet) {
        mSettings.winW = std::clamp(mSettings.winW, 520.0f, 10000.0f);
        mSettings.winH = std::clamp(mSettings.winH, 380.0f, 10000.0f);
        if (!std::isfinite(mSettings.winX)) mSettings.winX = 60.0f;
        if (!std::isfinite(mSettings.winY)) mSettings.winY = 60.0f;
    }
}

// 把“显示值”（主题渐变动画用）立即对齐到当前目标设置（载入/首帧/动画关闭时）
void UiTheme::snapShownToTarget() {
    mDarkMix = mSettings.dark ? 1.0f : 0.0f;
    ImVec4 const a = mSettings.accentIdx >= 0 && mSettings.accentIdx < kAccentPresetCount
                         ? accentPresetColor(mSettings.accentIdx)
                         : ImVec4(mSettings.accentRgb[0], mSettings.accentRgb[1], mSettings.accentRgb[2], 1.0f);
    mShownAccent[0] = a.x;
    mShownAccent[1] = a.y;
    mShownAccent[2] = a.z;
    mShownOpacity   = mSettings.bgOpacity;
}

void UiTheme::load() {
    mSettings = UiSettings{};
    std::string const path = configPath();
    if (!path.empty()) {
        try {
            std::string const text = readAllText(path);
            if (!text.empty()) {
                auto j = nlohmann::json::parse(text, nullptr, false);
                if (!j.is_discarded() && j.is_object()) {
                    if (j.contains("fontSize") && j["fontSize"].is_number()) mSettings.fontSize = j["fontSize"].get<float>();
                    if (j.contains("dark") && j["dark"].is_boolean()) mSettings.dark = j["dark"].get<bool>();
                    if (j.contains("animations") && j["animations"].is_boolean()) mSettings.animations = j["animations"].get<bool>();
                    if (j.contains("accentIdx") && j["accentIdx"].is_number_integer()) mSettings.accentIdx = j["accentIdx"].get<int>();
                    if (j.contains("accent") && j["accent"].is_array() && j["accent"].size() >= 3) {
                        for (int i = 0; i < 3; ++i) {
                            if (j["accent"][i].is_number()) mSettings.accentRgb[i] = j["accent"][i].get<float>();
                        }
                    }
                    if (j.contains("bgOpacity") && j["bgOpacity"].is_number()) mSettings.bgOpacity = j["bgOpacity"].get<float>();
                    if (j.contains("navStyle") && j["navStyle"].is_number_integer()) mSettings.navStyle = j["navStyle"].get<int>();
                    if (j.contains("swapMapButtons") && j["swapMapButtons"].is_boolean()) mSettings.swapMapButtons = j["swapMapButtons"].get<bool>();
                    if (j.contains("editorKey") && j["editorKey"].is_number_integer()) mSettings.editorKey = j["editorKey"].get<int>();
                    if (j.contains("nbtZhAnnotations") && j["nbtZhAnnotations"].is_boolean()) mSettings.nbtZhAnnotations = j["nbtZhAnnotations"].get<bool>();
                    if (j.contains("tooltipOpacity") && j["tooltipOpacity"].is_number()) mSettings.tooltipOpacity = j["tooltipOpacity"].get<float>();
                    if (j.contains("descMode") && j["descMode"].is_number_integer()) mSettings.descMode = j["descMode"].get<int>();
                    if (j.contains("biomeListHeight") && j["biomeListHeight"].is_number()) mSettings.biomeListHeight = j["biomeListHeight"].get<float>();
                    if (j.contains("hsaListHeight") && j["hsaListHeight"].is_number()) mSettings.hsaListHeight = j["hsaListHeight"].get<float>();
                    if (j.contains("cursorScale") && j["cursorScale"].is_number()) mSettings.cursorScale = j["cursorScale"].get<float>();
                    if (j.contains("invTagHeight") && j["invTagHeight"].is_number()) mSettings.invTagHeight = j["invTagHeight"].get<float>();
                    if (j.contains("defaultCursorScale") && j["defaultCursorScale"].is_number()) mSettings.defaultCursorScale = j["defaultCursorScale"].get<float>();
                    // 经典页签顺序 / 独立窗口（校验交给 TabManager::setState）
                    if (j.contains("tabOrder") && j["tabOrder"].is_array()) {
                        for (auto const& v : j["tabOrder"]) {
                            if (v.is_number_integer()) mSettings.tabOrder.push_back(v.get<int>());
                        }
                    }
                    if (j.contains("activeTab") && j["activeTab"].is_number_integer()) mSettings.activeTab = j["activeTab"].get<int>();
                    if (j.contains("winX") && j["winX"].is_number() && j.contains("winY") && j["winY"].is_number()
                        && j.contains("winW") && j["winW"].is_number() && j.contains("winH") && j["winH"].is_number()) {
                        mSettings.winX = j["winX"].get<float>();
                        mSettings.winY = j["winY"].get<float>();
                        mSettings.winW = j["winW"].get<float>();
                        mSettings.winH = j["winH"].get<float>();
                        mSettings.winGeomSet = true;
                    }
                    if (j.contains("detachedTabs") && j["detachedTabs"].is_array()) {
                        for (auto const& v : j["detachedTabs"]) {
                            if (!v.is_object()) continue;
                            DetachedTabSetting d;
                            if (v.contains("page") && v["page"].is_number_integer()) d.page = v["page"].get<int>();
                            if (v.contains("x") && v["x"].is_number()) d.x = v["x"].get<float>();
                            if (v.contains("y") && v["y"].is_number()) d.y = v["y"].get<float>();
                            if (v.contains("w") && v["w"].is_number()) d.w = v["w"].get<float>();
                            if (v.contains("h") && v["h"].is_number()) d.h = v["h"].get<float>();
                            if (v.contains("pos") && v["pos"].is_number_integer()) d.pos = v["pos"].get<int>();
                            mSettings.detachedTabs.push_back(d);
                        }
                    }
                    auto readAnim = [&](char const* key, bool& out) {
                        if (j.contains(key) && j[key].is_boolean()) out = j[key].get<bool>();
                    };
                    readAnim("animTheme", mSettings.animTheme);
                    readAnim("animPage", mSettings.animPage);
                    readAnim("animNav", mSettings.animNav);
                    readAnim("animMap", mSettings.animMap);
                    readAnim("animMarch", mSettings.animMarch);
                    readAnim("animBlink", mSettings.animBlink);
                    readAnim("animScroll", mSettings.animScroll);
                    diag::log("UiTheme: loaded settings from %s", path.c_str());
                }
            }
        } catch (...) {
            diag::log("UiTheme: failed to load %s, using defaults", path.c_str());
        }
    }
    clampSettings();
    snapShownToTarget(); // 启动时直接呈现已保存的主题，不做渐变
    mLoaded = true;
}

void UiTheme::save() {
    std::string const path = configPath();
    if (path.empty()) return;
    try {
        nlohmann::json j;
        j["version"]    = 1;
        j["fontSize"]   = mSettings.fontSize;
        j["dark"]       = mSettings.dark;
        j["animations"] = mSettings.animations;
        j["accentIdx"]  = mSettings.accentIdx;
        j["accent"]     = {mSettings.accentRgb[0], mSettings.accentRgb[1], mSettings.accentRgb[2]};
        j["bgOpacity"]  = mSettings.bgOpacity;
        j["navStyle"]   = mSettings.navStyle;
        j["swapMapButtons"] = mSettings.swapMapButtons;
        j["editorKey"]      = mSettings.editorKey;
        j["nbtZhAnnotations"] = mSettings.nbtZhAnnotations;
        j["tooltipOpacity"] = mSettings.tooltipOpacity;
        j["descMode"]       = mSettings.descMode;
        j["biomeListHeight"] = mSettings.biomeListHeight;
        j["hsaListHeight"]   = mSettings.hsaListHeight;
        j["cursorScale"]     = mSettings.cursorScale;
        j["invTagHeight"]    = mSettings.invTagHeight;
        j["defaultCursorScale"] = mSettings.defaultCursorScale;
        if (!mSettings.tabOrder.empty()) j["tabOrder"] = mSettings.tabOrder;
        j["activeTab"] = mSettings.activeTab;
        if (mSettings.winGeomSet) {
            j["winX"] = mSettings.winX;
            j["winY"] = mSettings.winY;
            j["winW"] = mSettings.winW;
            j["winH"] = mSettings.winH;
        }
        if (!mSettings.detachedTabs.empty()) {
            nlohmann::json arr = nlohmann::json::array();
            for (auto const& d : mSettings.detachedTabs) {
                arr.push_back({{"page", d.page}, {"x", d.x}, {"y", d.y}, {"w", d.w}, {"h", d.h}, {"pos", d.pos}});
            }
            j["detachedTabs"] = arr;
        }
        j["animTheme"]  = mSettings.animTheme;
        j["animPage"]   = mSettings.animPage;
        j["animNav"]    = mSettings.animNav;
        j["animMap"]    = mSettings.animMap;
        j["animMarch"]  = mSettings.animMarch;
        j["animBlink"]  = mSettings.animBlink;
        j["animScroll"] = mSettings.animScroll;
        std::filesystem::path p(path);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (f) {
            std::string const s = j.dump(2);
            f.write(s.data(), static_cast<std::streamsize>(s.size()));
            f.put('\n');
        }
    } catch (...) {
        diag::log("UiTheme: failed to save settings");
    }
    mSavePending = false;
}

void UiTheme::flush() {
    if (mSavePending) save();
}

void UiTheme::commit() {
    clampSettings();
    bool const fontChanged = std::lround(mSettings.fontSize) != mBuiltFontSize;
    auto       now         = std::chrono::steady_clock::now();
    if (fontChanged) {
        mFontRebuildPending = true;
        mFontDirtyAt        = now;
    }
    mSavePending = true;
    mSaveAt      = now;
}

void UiTheme::resetDefaults() {
    UiSettings const def;
    mSettings = def;
    commit();
    diag::log("UiTheme: settings reset to defaults");
}

int UiTheme::desiredFontSize() const {
    return static_cast<int>(std::lround(std::clamp(mSettings.fontSize, static_cast<float>(kMinFontSize), static_cast<float>(kMaxFontSize))));
}

void UiTheme::noteBuiltFontSize(int px) {
    mBuiltFontSize      = px;
    mFontRebuildPending = false;
}

float UiTheme::dt() const {
    float d = ImGui::GetIO().DeltaTime;
    if (!(d > 0.0f) || d > 0.2f) d = 1.0f / 60.0f;
    return d;
}

ImVec4 UiTheme::accent() const {
    return ImVec4(mShownAccent[0], mShownAccent[1], mShownAccent[2], 1.0f);
}

ImVec4 UiTheme::accentText() const {
    return luminance(accent()) > 0.62f ? ImVec4(0.075f, 0.085f, 0.105f, 1.0f) : ImVec4(0.985f, 0.99f, 1.0f, 1.0f);
}

// 文字色随深/浅色渐变平滑过渡（避免切主题时提示色硬跳）
ImVec4 UiTheme::warnText() const {
    return mix4(ImVec4(0.72f, 0.38f, 0.02f, 1.0f), ImVec4(1.00f, 0.82f, 0.35f, 1.0f), mDarkMix);
}

ImVec4 UiTheme::okText() const {
    return mix4(ImVec4(0.07f, 0.48f, 0.16f, 1.0f), ImVec4(0.55f, 0.90f, 0.55f, 1.0f), mDarkMix);
}

ImVec4 UiTheme::errText() const {
    return mix4(ImVec4(0.74f, 0.10f, 0.10f, 1.0f), ImVec4(1.00f, 0.45f, 0.45f, 1.0f), mDarkMix);
}

ImVec4 UiTheme::mutedText() const {
    return mix4(ImVec4(0.40f, 0.43f, 0.49f, 1.0f), ImVec4(0.60f, 0.63f, 0.70f, 1.0f), mDarkMix);
}

ImU32 UiTheme::accentU32(float alpha) const {
    ImVec4 const c = accent();
    auto         ch = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    return IM_COL32(ch(c.x), ch(c.y), ch(c.z), ch(alpha));
}

ImU32 UiTheme::selectionRowColor() const {
    return accentU32(0.24f + 0.06f * mDarkMix);
}

void UiTheme::pushAccentButton() {
    auto& t = getInstance();
    ImGui::PushStyleColor(ImGuiCol_Button, t.accent());
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, mix4(t.accent(), ImVec4(1, 1, 1, 1), 0.16f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, mix4(t.accent(), ImVec4(0, 0, 0, 1), 0.14f));
    ImGui::PushStyleColor(ImGuiCol_Text, t.accentText());
}

void UiTheme::popAccentButton() { ImGui::PopStyleColor(4); }

// ---------------------------------------------------------------------------
// 样式配色（深/浅色 + 主题色 + 背景不透明度）
// ---------------------------------------------------------------------------

void UiTheme::applyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();

    float const  dm  = std::clamp(mDarkMix, 0.0f, 1.0f);       // 0=浅色 1=深色（渐变中为中间值）
    float const  op  = std::clamp(mShownOpacity, 0.30f, 1.00f);
    ImVec4 const acc = accent();
    ImVec4 const white(1.0f, 1.0f, 1.0f, 1.0f);

    auto pick = [dm](ImVec4 dark, ImVec4 light) { return mix4(light, dark, dm); };
    auto lerpf = [dm](float dark, float light) { return light + (dark - light) * dm; };

    ImVec4 const bg0   = pick(ImVec4(0.062f, 0.068f, 0.086f, 1.0f), ImVec4(0.930f, 0.938f, 0.952f, 1.0f));
    ImVec4 const panel = pick(ImVec4(0.105f, 0.116f, 0.144f, 1.0f), ImVec4(0.985f, 0.988f, 0.994f, 1.0f));
    ImVec4 const frame = pick(ImVec4(0.152f, 0.168f, 0.202f, 1.0f), ImVec4(0.878f, 0.890f, 0.914f, 1.0f));
    ImVec4 const text  = pick(ImVec4(0.930f, 0.940f, 0.960f, 1.0f), ImVec4(0.075f, 0.085f, 0.105f, 1.0f));
    ImVec4 const muted = pick(ImVec4(0.560f, 0.590f, 0.660f, 1.0f), ImVec4(0.420f, 0.450f, 0.500f, 1.0f));
    ImVec4 const border = withA(
        pick(mix4(ImVec4(0.42f, 0.46f, 0.56f, 1.0f), acc, 0.30f), mix4(ImVec4(0.62f, 0.65f, 0.70f, 1.0f), acc, 0.30f)),
        lerpf(0.50f, 0.65f)
    );

    float const btnTint       = lerpf(0.22f, 0.16f);
    float const btnHoverTint  = lerpf(0.42f, 0.30f);
    float const btnActiveTint = lerpf(0.62f, 0.48f);
    ImVec4 const btnBase = pick(mix4(panel, frame, 0.55f), mix4(ImVec4(0.90f, 0.91f, 0.94f, 1.0f), acc, 0.10f));

    // ---- 基础样式尺寸（随字号适度缩放）----
    float const fs = std::clamp(mSettings.fontSize, static_cast<float>(kMinFontSize), static_cast<float>(kMaxFontSize));
    float const sc = std::clamp(fs / 18.0f, 0.86f, 1.30f);

    s.Alpha                     = 1.0f;
    s.DisabledAlpha             = 0.55f;
    s.WindowPadding             = ImVec2(12.0f * sc, 9.0f * sc);
    s.WindowRounding            = 10.0f;
    s.WindowBorderSize          = 1.0f;
    s.WindowMinSize             = ImVec2(660.0f, 400.0f);
    s.WindowTitleAlign          = ImVec2(0.0f, 0.5f);
    s.ChildRounding             = 8.0f;
    s.ChildBorderSize           = 1.0f;
    s.PopupRounding             = 8.0f;
    s.PopupBorderSize           = 1.0f;
    s.FramePadding              = ImVec2(6.0f * sc, 4.0f * sc);
    s.FrameRounding             = 5.0f;
    s.FrameBorderSize           = 0.0f;
    s.ItemSpacing               = ImVec2(8.0f * sc, 5.0f * sc);
    s.ItemInnerSpacing          = ImVec2(6.0f * sc, 4.0f * sc);
    s.CellPadding               = ImVec2(5.0f * sc, 3.0f * sc);
    s.IndentSpacing             = 18.0f * sc;
    s.ScrollbarSize             = 13.0f * sc;
    s.ScrollbarRounding         = 8.0f;
    s.GrabMinSize               = 11.0f * sc;
    s.GrabRounding              = 5.0f;
    s.TabRounding               = 6.0f;
    s.TabBorderSize             = 0.0f;
    s.TabBarBorderSize          = 1.0f;
    s.TabBarOverlineSize        = 2.0f;
    s.ButtonTextAlign           = ImVec2(0.5f, 0.5f);
    s.SelectableTextAlign       = ImVec2(0.0f, 0.0f);
    s.SeparatorTextAlign        = ImVec2(0.0f, 0.5f);
    s.SeparatorTextPadding      = ImVec2(9.0f * sc, 4.0f * sc);
    s.SeparatorTextBorderSize   = 1.0f;
    s.DisabledAlpha             = 0.55f;

    // ---- 颜色（深/浅色按 dm 混合，主题色与不透明度用显示值，实现平滑渐变）----
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                  = text;
    c[ImGuiCol_TextDisabled]          = muted;
    c[ImGuiCol_WindowBg]              = withA(bg0, op);
    c[ImGuiCol_ChildBg]               = withA(panel, std::min(1.0f, op * 0.92f));
    c[ImGuiCol_PopupBg]               = withA(mix4(bg0, panel, 0.55f), std::min(1.0f, op + 0.06f));
    c[ImGuiCol_Border]                = border;
    c[ImGuiCol_BorderShadow]          = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]               = withA(frame, lerpf(std::max(0.75f, op), 1.0f));
    c[ImGuiCol_FrameBgHovered]        = mix4(frame, acc, lerpf(0.22f, 0.16f));
    c[ImGuiCol_FrameBgActive]         = mix4(frame, acc, lerpf(0.38f, 0.28f));
    c[ImGuiCol_TitleBg]               = withA(mix4(bg0, acc, lerpf(0.16f, 0.10f)), std::min(1.0f, op * 0.96f));
    c[ImGuiCol_TitleBgActive]         = withA(mix4(bg0, acc, lerpf(0.40f, 0.26f)), std::min(1.0f, op + 0.02f));
    c[ImGuiCol_TitleBgCollapsed]      = withA(bg0, std::min(1.0f, op * 0.75f));
    c[ImGuiCol_MenuBarBg]             = withA(mix4(bg0, panel, 0.5f), std::min(1.0f, op + 0.01f));
    c[ImGuiCol_ScrollbarBg]           = withA(bg0, std::min(1.0f, op * 0.65f));
    c[ImGuiCol_ScrollbarGrab]         = mix4(frame, acc, 0.28f);
    c[ImGuiCol_ScrollbarGrabHovered]  = mix4(frame, acc, 0.48f);
    c[ImGuiCol_ScrollbarGrabActive]   = acc;
    c[ImGuiCol_CheckMark]             = acc;
    c[ImGuiCol_SliderGrab]            = acc;
    c[ImGuiCol_SliderGrabActive]      = mix4(acc, white, 0.30f);
    c[ImGuiCol_Button]                = mix4(btnBase, acc, btnTint);
    c[ImGuiCol_ButtonHovered]         = mix4(btnBase, acc, btnHoverTint);
    c[ImGuiCol_ButtonActive]          = mix4(btnBase, acc, btnActiveTint);
    c[ImGuiCol_Header]                = mix4(panel, acc, lerpf(0.26f, 0.20f));
    c[ImGuiCol_HeaderHovered]         = mix4(panel, acc, lerpf(0.42f, 0.32f));
    c[ImGuiCol_HeaderActive]          = mix4(panel, acc, lerpf(0.58f, 0.44f));
    c[ImGuiCol_Separator]             = pick(ImVec4(1, 1, 1, 0.10f), ImVec4(0, 0, 0, 0.10f));
    c[ImGuiCol_SeparatorHovered]      = withA(acc, 0.70f);
    c[ImGuiCol_SeparatorActive]       = acc;
    c[ImGuiCol_ResizeGrip]            = withA(acc, 0.28f);
    c[ImGuiCol_ResizeGripHovered]     = withA(acc, 0.55f);
    c[ImGuiCol_ResizeGripActive]      = acc;
    c[ImGuiCol_TabHovered]            = mix4(bg0, acc, lerpf(0.42f, 0.28f));
    c[ImGuiCol_Tab]                   = withA(mix4(bg0, panel, 0.55f), std::min(1.0f, op * 0.96f));
    c[ImGuiCol_TabSelected]           = withA(mix4(bg0, acc, lerpf(0.46f, 0.30f)), std::min(1.0f, op + 0.03f));
    c[ImGuiCol_TabSelectedOverline]   = acc;
    c[ImGuiCol_TabDimmed]             = withA(mix4(bg0, panel, 0.35f), std::min(1.0f, op * 0.90f));
    c[ImGuiCol_TabDimmedSelected]     = withA(mix4(bg0, acc, lerpf(0.28f, 0.18f)), std::min(1.0f, op * 0.95f));
    c[ImGuiCol_TabDimmedSelectedOverline] = withA(acc, 0.45f);
    c[ImGuiCol_PlotLines]             = withA(text, 0.70f);
    c[ImGuiCol_PlotLinesHovered]      = acc;
    c[ImGuiCol_PlotHistogram]         = acc;
    c[ImGuiCol_PlotHistogramHovered]  = mix4(acc, white, 0.30f);
    c[ImGuiCol_TableHeaderBg]         = mix4(panel, acc, lerpf(0.20f, 0.15f));
    c[ImGuiCol_TableBorderStrong]     = border;
    c[ImGuiCol_TableBorderLight]      = withA(border, border.w * 0.55f);
    c[ImGuiCol_TableRowBg]            = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt]         = pick(ImVec4(1, 1, 1, 0.035f), ImVec4(0, 0, 0, 0.030f));
    c[ImGuiCol_TextLink]              = acc;
    c[ImGuiCol_TextSelectedBg]        = withA(acc, 0.38f);
    c[ImGuiCol_DragDropTarget]        = acc;
    c[ImGuiCol_NavCursor]             = acc;
    c[ImGuiCol_NavWindowingHighlight] = withA(acc, 0.85f);
    c[ImGuiCol_NavWindowingDimBg]     = pick(ImVec4(0, 0, 0, 0.30f), ImVec4(0.15f, 0.16f, 0.20f, 0.25f));
    c[ImGuiCol_ModalWindowDimBg]      = pick(ImVec4(0, 0, 0, 0.50f), ImVec4(0.15f, 0.16f, 0.20f, 0.35f));
}
// ---------------------------------------------------------------------------
// 字体（按字号重建图集；拖动字号时先用 FontGlobalScale 平滑预览）
// ---------------------------------------------------------------------------

bool UiTheme::rebuildFontAt(int px) {
    ImGuiIO& io = ImGui::GetIO();
    int const prev = mBuiltFontSize > 0 ? mBuiltFontSize : 18;
    ImFont*   font = nullptr;

    // 先释放旧字体纹理/设备对象，避免重建期间同时占用两份较大的中文字体图集
    ImGui_ImplDX11_InvalidateDeviceObjects();

    for (int attempt = 0; attempt < 2 && !font; ++attempt) {
        int const size = attempt == 0 ? px : prev;
        io.Fonts->Clear();
        ImFont* f = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\msyh.ttc", static_cast<float>(size), nullptr, io.Fonts->GetGlyphRangesChineseFull());
        if (f && io.Fonts->Build()) {
            font           = f;
            mBuiltFontSize = size;
        }
    }
    if (!font) {
        // 极端情况下两份都失败：退回 ImGui 默认字体，至少保证界面还能显示
        io.Fonts->Clear();
        io.Fonts->AddFontDefault();
        io.Fonts->Build();
        mBuiltFontSize = 18;
        diag::log("UiTheme: font rebuild FAILED (target %d px), fell back to default font", px);
    }
    ImGui_ImplDX11_CreateDeviceObjects();
    if (font) diag::log("UiTheme: font rebuilt at %d px", mBuiltFontSize);
    return mBuiltFontSize == px;
}

void UiTheme::prepareFrame() {
    if (!ImGui::GetCurrentContext()) return;
    auto const now = std::chrono::steady_clock::now();

    // 延迟保存（拖动滑块时先不写盘，松手后保存）
    if (mSavePending) {
        bool const idle = !ImGui::IsAnyItemActive();
        bool const old  = std::chrono::duration_cast<std::chrono::milliseconds>(now - mSaveAt).count() > 600;
        if (idle || old) save();
    }

    // 字体重建：字号变化且控件已松开（或停留 450ms 以上）时按目标字号重建图集；拖动中先用缩放预览
    int const target = desiredFontSize();
    if (mFontRebuildPending && target != mBuiltFontSize) {
        bool const released = !ImGui::IsAnyItemActive();
        bool const old      = std::chrono::duration_cast<std::chrono::milliseconds>(now - mFontDirtyAt).count() > 450;
        if (released || old) {
            rebuildFontAt(target);
            mFontRebuildPending = (mBuiltFontSize != target);
        }
    } else if (target == mBuiltFontSize) {
        mFontRebuildPending = false;
    }

    ImGuiIO& io = ImGui::GetIO();
    io.FontGlobalScale = (mBuiltFontSize > 0) ? (mSettings.fontSize / static_cast<float>(mBuiltFontSize)) : 1.0f;

    // 主题渐变动画：深/浅色混合、主题色、背景不透明度向目标平滑过渡（界面动画关闭时立即对齐）
    {
        float const dt = std::clamp(io.DeltaTime, 0.0f, 0.10f);
        if (!mSettings.animations || !mSettings.animTheme || dt <= 0.0f) {
            snapShownToTarget();
        } else {
            ImVec4 const targetAccent =
                (mSettings.accentIdx >= 0 && mSettings.accentIdx < kAccentPresetCount)
                    ? accentPresetColor(mSettings.accentIdx)
                    : ImVec4(mSettings.accentRgb[0], mSettings.accentRgb[1], mSettings.accentRgb[2], 1.0f);
            auto approach = [dt](float& v, float target, float speed) {
                float const k = 1.0f - std::exp(-dt * speed);
                v += (target - v) * k;
                if (std::fabs(target - v) < 0.0025f) v = target;
            };
            approach(mDarkMix, mSettings.dark ? 1.0f : 0.0f, 11.0f); // 深/浅色渐变约 0.25s
            approach(mShownAccent[0], targetAccent.x, 10.0f);
            approach(mShownAccent[1], targetAccent.y, 10.0f);
            approach(mShownAccent[2], targetAccent.z, 10.0f);
            approach(mShownOpacity, mSettings.bgOpacity, 12.0f);
        }
    }

    applyStyle();
}

} // namespace bedieditor
