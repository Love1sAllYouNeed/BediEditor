#pragma once

#include <imgui.h>

#include <chrono>
#include <string>
#include <vector>

namespace bedieditor {

// 独立页签窗口的几何（经典页签模式下把页签拖出主窗口；随 ui.json 持久化）
struct DetachedTabSetting {
    int   page = 0;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    int   pos = 0; // 合并回主窗口时的恢复位置（主窗口页签序号）
};

// 界面外观设置（「设置」页可调；保存在 mods/BediEditor/ui.json）
struct UiSettings {
    float fontSize   = 18.0f;                        // 字号 px（14..24；松手后重建字体图集）
    bool  dark       = true;                         // true=深色 / false=浅色
    bool  animations = true;                         // 界面动画总开关（关闭后以下各项全部关闭）
    // ---- 各项动画细分开关（受 animations 总开关约束）----
    bool  animTheme  = true;                         // 深/浅色、主题色、背景不透明度渐变
    bool  animPage   = true;                         // 页面切换淡入 / 窗口淡入与关闭淡出
    bool  animNav    = true;                         // 导航高亮胶囊滑动
    bool  animMap    = true;                         // 地图平滑缩放 / 平滑跟随
    bool  animMarch  = true;                         // 选框流动虚线
    bool  animBlink  = true;                         // 「已修改（未写入）」闪烁
    bool  animScroll = true;                         // 界面平滑滚动（主窗口设置/关于等页面、列表、NBT 树）
    int   accentIdx  = 0;                            // 主题色：0..7 预设；kCustomAccentIndex=自定义
    float accentRgb[3] = {0.26f, 0.62f, 0.96f};      // 自定义主题色（0..1）
    float bgOpacity  = 0.94f;                        // 窗口/面板/弹窗背景不透明度（0.30..1.00）
    float tooltipOpacity = 0.96f;                    // 悬停提示框背景不透明度（0.30..1.00）
    int   navStyle   = 1;                            // 顶部导航栏：0=经典页签，1=胶囊导航（可点击/拖动切换）
    bool  swapMapButtons = false;                    // 地图内左右键功能互换：false=左键平移/右键选取，true=右键平移/左键选取
    int   editorKey  = 0x4D;                         // 打开/关闭编辑器的按键（Win32 虚拟键码；默认 0x4D='M'；可在设置页更改）
    bool  nbtZhAnnotations = true;                   // NBT 树标签旁显示中文注解（参考 MCWiki 基岩版存档格式）
    int   descMode   = 1;                            // 页面描述：0=保留控件旁文字描述，1=精简（移入悬停提示）
    float biomeListHeight = 180.0f;                  // 群系列表高度（可在群系页拖动分隔条调整；80..600）
    float hsaListHeight   = 200.0f;                  // HSA 读取结果列表高度（可在区块页拖动分隔条调整；80..600）
    float invTagHeight   = 260.0f;                    // 物品栏弹窗内 tag 编辑区高度（120..600；弹窗内拖拽分隔条调整）
    float cursorScale     = 1.0f;                    // 地图选区自绘光标缩放（0.50..2.00；设置页「地图光标」可调并实时预览）
    float defaultCursorScale = 1.0f;                 // 默认鼠标光标（箭头 / 文本 I 型 / 窗口缩放）缩放（0.50..2.00；设置页「默认光标」可调并实时预览）
    // ---- 经典页签布局（可拖动排序 / 拖出为新窗口；仅经典页签模式）----
    std::vector<int>                tabOrder;      // 主窗口页签顺序（page id；空 = 默认 0..8）
    std::vector<DetachedTabSetting> detachedTabs;  // 独立窗口（按页）
    int                             activeTab = 0; // 主窗口当前页
    // ---- 主窗口位置 / 大小（关闭游戏后恢复；winGeomSet=false 时用默认 820×600 自动位置）----
    bool  winGeomSet = false;
    float winX = 60.0f, winY = 60.0f, winW = 820.0f, winH = 600.0f;
};

// 全局界面主题：样式配色（深/浅色 + 主题色 + 背景不透明度）、字体大小、界面动画开关、设置持久化。
class UiTheme {
public:
    static UiTheme& getInstance();

    static constexpr int kMinFontSize       = 14;
    static constexpr int kMaxFontSize       = 24;
    static constexpr int kAccentPresetCount = 8;
    static constexpr int kCustomAccentIndex = kAccentPresetCount;
    static constexpr int kNavStyleClassic   = 0;
    static constexpr int kNavStylePill      = 1;
    static constexpr int kDescModeInline    = 0; // 保留页面文字描述
    static constexpr int kDescModeCompact   = 1; // 精简：描述移入悬停提示
    static constexpr float kMinBiomeListHeight = 80.0f;
    static constexpr float kMaxBiomeListHeight = 600.0f;
    static constexpr float kMinHsaListHeight   = 80.0f;
    static constexpr float kMaxHsaListHeight   = 600.0f;
    static constexpr float kMinInvTagHeight    = 120.0f;
    static constexpr float kMaxInvTagHeight    = 600.0f;
    static constexpr float kDefaultInvTagHeight = 260.0f;
    static constexpr float kMinCursorScale     = 0.5f;
    static constexpr float kMaxCursorScale     = 2.0f;
    static constexpr float kDefaultCursorScale = 1.0f;
    static constexpr float kMinDefaultCursorScale     = 0.5f;
    static constexpr float kMaxDefaultCursorScale     = 2.0f;
    static constexpr float kDefaultDefaultCursorScale = 1.0f;

    static char const* accentPresetName(int index);
    static ImVec4      accentPresetColor(int index);

    // 从 mods/BediEditor/ui.json 载入（Mod load() 时调用；此时 ImGui 尚未创建）
    void load();
    // 立即写盘（设置改动后由 commit()/prepareFrame() 延迟保存；卸载时调用 flush）
    void save();
    void flush();

    UiSettings&       settings() { return mSettings; }
    UiSettings const& settings() const { return mSettings; }
    // 设置改动后调用：应用样式、安排字体重建/保存
    void commit();
    // 恢复默认设置（并生效、保存）
    void resetDefaults();

    // 字体：创建字体图集前取应加载的字号；加载完成后登记
    int  desiredFontSize() const;
    void noteBuiltFontSize(int px);

    // 每帧在 ImGui::NewFrame 之前调用：应用样式、重建字体（去抖）、设置预览缩放、保存设置
    void prepareFrame();

    // ---- 查询（其他界面用）----
    bool  dark() const { return mDarkMix > 0.5f; }   // 当前实际显示的模式（主题渐变过程中取中间值）
    bool  darkTarget() const { return mSettings.dark; }
    bool  animations() const { return mSettings.animations; }        // 总开关
    bool  animTheme() const { return mSettings.animations && mSettings.animTheme; }
    bool  animPage() const { return mSettings.animations && mSettings.animPage; }
    bool  animNav() const { return mSettings.animations && mSettings.animNav; }
    bool  animMap() const { return mSettings.animations && mSettings.animMap; }
    bool  animMarch() const { return mSettings.animations && mSettings.animMarch; }
    bool  animBlink() const { return mSettings.animations && mSettings.animBlink; }
    bool  animScroll() const { return mSettings.animations && mSettings.animScroll; }
    bool  compactHints() const { return mSettings.descMode == kDescModeCompact; }
    float darkMix() const { return mDarkMix; }
    float time() const { return static_cast<float>(ImGui::GetTime()); }
    float dt() const;

    ImVec4 accent() const;
    ImVec4 accentText() const;    // 主题色底上的文字色（按亮度自动取黑/白）
    ImVec4 warnText() const;      // 提示 / 警告文字
    ImVec4 okText() const;        // 成功文字
    ImVec4 errText() const;       // 错误文字
    ImVec4 mutedText() const;     // 次要文字
    ImU32  accentU32(float alpha = 1.0f) const;
    ImU32  selectionRowColor() const; // NBT 选中行高亮

    // 以主题色高亮显示“当前选中”的按钮：push 后画按钮再 pop
    static void pushAccentButton();
    static void popAccentButton();

private:
    UiTheme() = default;

    void        applyStyle();
    void        snapShownToTarget(); // 显示值立即对齐目标（载入 / 动画关闭 / 首帧）
    bool        rebuildFontAt(int px);
    void        clampSettings();
    std::string configPath() const;

    UiSettings mSettings;
    bool       mLoaded = false;

    // 主题渐变动画：显示值向目标值平滑过渡（深/浅色混合、主题色、背景不透明度）
    float mDarkMix        = 1.0f;
    float mShownAccent[3] = {0.26f, 0.62f, 0.96f};
    float mShownOpacity   = 0.94f;

    int    mBuiltFontSize      = 18;
    bool   mFontRebuildPending = false;
    bool   mSavePending        = false;
    std::chrono::steady_clock::time_point mFontDirtyAt{};
    std::chrono::steady_clock::time_point mSaveAt{};
};

} // namespace bedieditor
