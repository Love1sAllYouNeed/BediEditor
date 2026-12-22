#include "ui/EditorWindow.h"

#include "helper/InputHandler.h"
#include "ui/BiomePanel.h"
#include "ui/BlockInspector.h"
#include "ui/ChunkPanel.h"
#include "ui/EntityInspector.h"
#include "ui/MapView.h"
#include "ui/PlayerPanel.h"
#include "ui/SettingsPanel.h"
#include "ui/StructurePanel.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"
#include "world/ChunkOps.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace bedieditor {

EditorWindow& EditorWindow::getInstance() {
    static EditorWindow instance;
    return instance;
}

void EditorWindow::setOpen(bool open) {
    mOpen = open;
    if (open) {
        MapView::getInstance().resetView();
    }
}

void EditorWindow::draw() {
    // 检测开关状态转换：点 X 的那一帧 Begin 返回 true，下一帧才走 early-return，
    // 所以恢复鼠标状态必须在这里做（否则 X 关闭后光标残留）。
    static bool s_wasOpen = false;
    if (mOpen != s_wasOpen) {
        if (!mOpen) {
            InputHandler::restoreMouseState();
        } else {
            mOpenTime = static_cast<float>(ImGui::GetTime()); // 打开动画起点
            // 内容区也做淡入（覆盖地图画布/子窗口等自绘内容；窗口框架由 style.Alpha 淡入）
            mPageFade = UiTheme::getInstance().animPage() ? 0.0f : 1.0f;
        }
        s_wasOpen = mOpen;
    }

    if (!mOpen) return;

    // 窗口淡入动画（界面动画开启时约 0.20s；关闭时直接显示）
    float const now    = static_cast<float>(ImGui::GetTime());
    float       openA  = 1.0f;
    if (UiTheme::getInstance().animPage()) {
        float const t = std::clamp((now - mOpenTime) / 0.20f, 0.0f, 1.0f);
        openA         = 1.0f - std::pow(1.0f - t, 3.0f); // easeOutCubic
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, openA);

    ImGui::SetNextWindowSize(ImVec2(820, 600), ImGuiCond_FirstUseEver);
    bool visible = ImGui::Begin("BediEditor - 世界编辑器", &mOpen, ImGuiWindowFlags_MenuBar);

    // 防崩溃：窗口不可见时跳过本帧内容（不访问游戏数据）
    if (!visible) {
        ImGui::End();
        ImGui::PopStyleVar();
        return;
    }

    if (ImGui::BeginMenuBar()) {
        ImGui::TextUnformatted("BediEditor 1.3.1");
        ImGui::EndMenuBar();
    }

    // 应用准星方块快照（与当前页签无关）
    MapView::getInstance().applyCrosshairSnapshot();

    // HSA / 群系修改后的「退出重进后生效」提示（跨页签一直显示，离开世界自动清空）
    {
        std::string const hint = ops::reloadHint();
        if (!hint.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, UiTheme::getInstance().warnText());
            ImGui::TextUnformatted(("提示：" + hint).c_str());
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if (ImGui::SmallButton("已重进/已重载")) ops::clearReloadHint();
            ImGui::Separator();
        }
    }

    // 顶部导航栏（经典页签 / 胶囊导航；点击或按住拖动切换页面）
    drawNavBar();

    // 当前页面 + 页面切换淡入
    ImVec2 const contentTop = ImGui::GetCursorScreenPos();
    drawPage();
    drawPageFadeOverlay(contentTop.x, contentTop.y);

    ImGui::End();
    ImGui::PopStyleVar();
}

namespace {

constexpr int kPageCount = 9;
char const* const kPageNames[kPageCount] = {"地图", "方块信息", "实体", "玩家", "结构", "区块", "群系", "设置", "关于"};

float navFontScale() { return std::clamp(ImGui::GetFontSize() / 18.0f, 0.86f, 1.30f); }

// 命中测试：鼠标 x 落在哪个导航项上（间隙取最近项）
int navHitTest(float mx, float const* xs, float const* ws, float gap, int count, bool nearestFallback) {
    for (int i = 0; i < count; ++i) {
        if (mx >= xs[i] - gap * 0.5f && mx <= xs[i] + ws[i] + gap * 0.5f) return i;
    }
    if (!nearestFallback) return -1;
    int   best = -1;
    float bestD = 1e9f;
    for (int i = 0; i < count; ++i) {
        float const d = std::fabs(mx - (xs[i] + ws[i] * 0.5f));
        if (d < bestD) {
            bestD = d;
            best  = i;
        }
    }
    return best;
}

} // namespace

void EditorWindow::setPage(int page) {
    if (page < 0 || page >= kPageCount || page == mPage) return;
    mPage     = page;
    mPageFade = UiTheme::getInstance().animPage() ? 0.0f : 1.0f;
}

void EditorWindow::drawPage() {
    switch (mPage) {
    case 0: drawMapTab(); break;
    case 1: drawInspectorTab(); break;
    case 2: EntityInspector::getInstance().draw(); break;
    case 3: PlayerPanel::getInstance().draw(); break;
    case 4: StructurePanel::getInstance().draw(); break;
    case 5: ChunkPanel::getInstance().draw(); break;
    case 6: BiomePanel::getInstance().draw(); break;
    case 7: drawSettingsTab(); break;
    case 8: drawAboutTab(); break;
    default: break;
    }
}

// 页面切换淡入：内容绘制完后，在内容区域叠一层窗口背景色，随 mPageFade 0→1 淡出。
// 用前景 DrawList 绘制：子窗口（NBT 树、地图画布、预览框等）有各自 DrawList，会晚于父窗口绘制，
// 只有前景层能同时覆盖“父窗口控件 + 子窗口 + 自绘地图”；界面动画关闭时不播放。
void EditorWindow::drawPageFadeOverlay(float topX, float topY) {
    UiTheme& theme = UiTheme::getInstance();
    if (mPageFade >= 1.0f) return;
    if (!theme.animPage() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        mPageFade = 1.0f;
        return;
    }
    mPageFade = std::min(1.0f, mPageFade + theme.dt() / 0.18f);
    if (mPageFade >= 1.0f) return;

    float const t = 1.0f - std::pow(1.0f - mPageFade, 3.0f); // easeOutCubic
    ImGuiStyle const& st = ImGui::GetStyle();
    ImVec2 const      wp = ImGui::GetWindowPos();
    ImVec2 const      ws = ImGui::GetWindowSize();
    ImVec2 const      oMin(topX - 2.0f, topY - 2.0f);
    ImVec2 const      oMax(wp.x + ws.x - st.WindowPadding.x + 4.0f, wp.y + ws.y - st.WindowPadding.y + 4.0f);
    ImVec4            bg  = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    bg.w *= (1.0f - t);

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(oMin, oMax, true);
    dl->AddRectFilled(oMin, oMax, ImGui::GetColorU32(bg));
    dl->PopClipRect();
}

void EditorWindow::drawNavBar() {
    UiTheme& theme = UiTheme::getInstance();
    // 切换导航样式时重置胶囊动画状态（避免从旧位置滑入）
    if (mLastNavStyle != theme.settings().navStyle) {
        mLastNavStyle = theme.settings().navStyle;
        mPillInit     = false;
    }
    if (theme.settings().navStyle == UiTheme::kNavStylePill) drawPillNav();
    else drawClassicNav();
}

// 胶囊导航：圆角轨道 + 主题色胶囊高亮（类似现代设置页的顶部导航），支持点击 / 按住左右拖动切换
void EditorWindow::drawPillNav() {
    UiTheme&   theme  = UiTheme::getInstance();
    float const availW = ImGui::GetContentRegionAvail().x;
    float const fontSz = ImGui::GetFontSize();
    float const sc     = navFontScale();
    float const trackH = std::max(fontSz + 14.0f, 30.0f * sc);
    float const inset  = 3.0f;
    ImVec2 const cur   = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##navPill", ImVec2(availW, trackH + 2.0f));
    ImVec2 const p0   = ImGui::GetItemRectMin();
    ImDrawList*  dl   = ImGui::GetWindowDrawList();
    float const  trackW = availW;

    // 轨道
    dl->AddRectFilled(p0, ImVec2(p0.x + trackW, p0.y + trackH), ImGui::GetColorU32(ImGuiCol_FrameBg), trackH * 0.5f);
    dl->AddRect(p0, ImVec2(p0.x + trackW, p0.y + trackH), ImGui::GetColorU32(ImGuiCol_Border), trackH * 0.5f, 0, 1.0f);

    // 标签宽度：自然宽度 + 均匀分散（类似参考图）；窗口过窄时压缩内边距
    float pad = 11.0f * sc;
    float widths[kPageCount] = {};
    float sumW = 0.0f;
    auto  compute = [&]() {
        sumW = 0.0f;
        for (int i = 0; i < kPageCount; ++i) {
            widths[i] = ImGui::CalcTextSize(kPageNames[i]).x + pad * 2.0f;
            sumW += widths[i];
        }
    };
    float const innerW = trackW - inset * 2.0f;
    compute();
    float gap = 2.0f;
    if (sumW + gap * (kPageCount - 1) > innerW) {
        pad = 6.0f;
        compute();
    }
    if (sumW + gap * (kPageCount - 1) > innerW) {
        gap = 0.0f;
        pad = 4.0f;
        compute();
    }
    float const extra = innerW - sumW - gap * (kPageCount - 1);
    if (extra > 0.0f && kPageCount > 1) gap = std::min(48.0f, gap + extra / (kPageCount - 1));
    float const totalW = sumW + gap * (kPageCount - 1);
    float       x      = p0.x + inset + std::max(0.0f, (innerW - totalW) * 0.5f);
    float       rectX[kPageCount] = {};
    for (int i = 0; i < kPageCount; ++i) {
        rectX[i] = x;
        x += widths[i] + gap;
    }

    // 命中：悬停 / 按住拖动（按下即切换，拖动经过其他项也切换）
    bool const hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    float const mx = ImGui::GetIO().MousePos.x;
    int const idx  = hot ? navHitTest(mx, rectX, widths, gap, kPageCount, true) : -1;
    if (ImGui::IsItemActive() && idx >= 0) setPage(idx);
    int const hoverIdx = (hot && idx >= 0 && idx != mPage) ? idx : -1;

    // 胶囊滑动动画
    float const targetX = rectX[mPage];
    float const targetW = widths[mPage];
    if (!mPillInit || !theme.animNav()) {
        mPillX    = targetX;
        mPillW    = targetW;
        mPillInit = true;
    } else {
        float const k = 1.0f - std::exp(-theme.dt() * 16.0f);
        mPillX += (targetX - mPillX) * k;
        mPillW += (targetW - mPillW) * k;
        if (std::fabs(targetX - mPillX) < 0.25f && std::fabs(targetW - mPillW) < 0.25f) {
            mPillX = targetX;
            mPillW = targetW;
        }
    }
    float const pillY0 = p0.y + inset;
    float const pillY1 = p0.y + trackH - inset;
    float const pillR  = (pillY1 - pillY0) * 0.5f;

    // 悬停高亮
    if (hoverIdx >= 0) {
        ImVec4 hc = ImGui::GetStyleColorVec4(ImGuiCol_TabHovered);
        hc.w      = 0.55f;
        dl->AddRectFilled(ImVec2(rectX[hoverIdx], pillY0), ImVec2(rectX[hoverIdx] + widths[hoverIdx], pillY1), ImGui::GetColorU32(hc), pillR);
    }
    // 当前胶囊：阴影 + 主题色填充
    dl->AddRectFilled(ImVec2(mPillX, pillY0 + 1.5f), ImVec2(mPillX + mPillW, pillY1 + 1.5f), ImGui::GetColorU32(ImVec4(0, 0, 0, theme.dark() ? 0.35f : 0.18f)), pillR);
    dl->AddRectFilled(ImVec2(mPillX, pillY0), ImVec2(mPillX + mPillW, pillY1), ImGui::GetColorU32(theme.accent()), pillR);

    // 文字
    ImFont* const font          = ImGui::GetFont();
    ImVec4 const  textOnAccent  = theme.accentText();
    ImVec4        textIdle      = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    textIdle.w                  = 0.62f;
    ImVec4 const  textHover     = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    for (int i = 0; i < kPageCount; ++i) {
        ImVec2 const ts = ImGui::CalcTextSize(kPageNames[i]);
        ImVec2 const tp(rectX[i] + (widths[i] - ts.x) * 0.5f, p0.y + (trackH - ts.y) * 0.5f);
        ImVec4 const tc = (i == mPage) ? textOnAccent : (i == hoverIdx ? textHover : textIdle);
        dl->AddText(font, fontSz, tp, ImGui::GetColorU32(tc), kPageNames[i]);
    }
    ImGui::Dummy(ImVec2(0.0f, 3.0f * sc)); // 与内容区间距
}

// 经典页签：按原 TabBar 风格绘制（圆角上沿 + 选中页签填充 + 主题色上划线），同样支持点击 / 拖动切换
void EditorWindow::drawClassicNav() {
    UiTheme&   theme  = UiTheme::getInstance();
    float const availW = ImGui::GetContentRegionAvail().x;
    float const fontSz = ImGui::GetFontSize();
    float const sc     = navFontScale();
    float const rowH   = std::max(fontSz + 12.0f, 32.0f * sc);
    ImVec2 const cur   = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##navClassic", ImVec2(availW, rowH + 2.0f));
    ImVec2 const p0  = ImGui::GetItemRectMin();
    ImDrawList*  dl  = ImGui::GetWindowDrawList();

    float pad = 13.0f * sc;
    float widths[kPageCount] = {};
    float sumW = 0.0f;
    auto  compute = [&]() {
        sumW = 0.0f;
        for (int i = 0; i < kPageCount; ++i) {
            widths[i] = ImGui::CalcTextSize(kPageNames[i]).x + pad * 2.0f;
            sumW += widths[i];
        }
    };
    compute();
    if (sumW > availW - 2.0f) {
        pad = 6.0f;
        compute();
    }
    if (sumW > availW - 2.0f) {
        pad = 3.0f;
        compute();
    }
    float x = p0.x;
    float rectX[kPageCount] = {};
    for (int i = 0; i < kPageCount; ++i) {
        rectX[i] = x;
        x += widths[i];
    }

    bool const hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    float const mx = ImGui::GetIO().MousePos.x;
    int const idx  = hot ? navHitTest(mx, rectX, widths, 0.0f, kPageCount, true) : -1;
    if (ImGui::IsItemActive() && idx >= 0) setPage(idx);
    int const hoverIdx = (hot && idx >= 0 && idx != mPage) ? idx : -1;

    float const baseY = p0.y + rowH;
    // 分隔底线
    dl->AddRectFilled(ImVec2(p0.x, baseY - 1.0f), ImVec2(p0.x + availW, baseY), ImGui::GetColorU32(ImGuiCol_Separator));
    // 悬停页签
    if (hoverIdx >= 0) {
        ImVec4 hc = ImGui::GetStyleColorVec4(ImGuiCol_TabHovered);
        hc.w      = 0.55f;
        dl->AddRectFilled(ImVec2(rectX[hoverIdx], p0.y + 3.0f), ImVec2(rectX[hoverIdx] + widths[hoverIdx], baseY), ImGui::GetColorU32(hc), 6.0f, ImDrawFlags_RoundCornersTop);
    }
    // 选中页签：填充（覆盖底线并略微连到内容区）+ 顶部主题色上划线
    dl->AddRectFilled(ImVec2(rectX[mPage], p0.y + 3.0f), ImVec2(rectX[mPage] + widths[mPage], baseY + 3.0f), ImGui::GetColorU32(ImGuiCol_TabSelected), 6.0f, ImDrawFlags_RoundCornersTop);
    dl->AddRectFilled(ImVec2(rectX[mPage] + 8.0f, p0.y + 3.0f), ImVec2(rectX[mPage] + widths[mPage] - 8.0f, p0.y + 5.5f), ImGui::GetColorU32(theme.accent()), 2.0f);

    // 文字
    ImFont* const font       = ImGui::GetFont();
    ImVec4 const  textActive = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    ImVec4        textIdle   = textActive;
    textIdle.w               = 0.62f;
    for (int i = 0; i < kPageCount; ++i) {
        ImVec2 const ts = ImGui::CalcTextSize(kPageNames[i]);
        ImVec2 const tp(rectX[i] + (widths[i] - ts.x) * 0.5f, p0.y + 3.0f + (rowH - 3.0f - ts.y) * 0.5f);
        ImVec4 const tc = (i == mPage) ? textActive : (i == hoverIdx ? textActive : textIdle);
        dl->AddText(font, fontSz, tp, ImGui::GetColorU32(tc), kPageNames[i]);
    }
    ImGui::Dummy(ImVec2(0.0f, 2.0f * sc));
}

void EditorWindow::drawSettingsTab() { SettingsPanel::getInstance().draw(); }

void EditorWindow::drawMapTab() {
    MapView& map = MapView::getInstance();

    bool follow = map.follow();
    if (ImGui::Checkbox("跟随玩家", &follow)) map.setFollow(follow);
    ImGui::SameLine();
    if (ImGui::Button("回到玩家")) map.resetView();
    ImGui::SameLine();
    if (ImGui::Button("刷新地图")) map.requestFullRescan();
    ImGui::SameLine();
    if (ImGui::Button("准星方块")) map.selectCrosshairBlock();
    ImGui::SameLine();
    if (ImGui::Button("清除选区")) map.clearSelection();
    ImGui::SameLine();
    ImGui::Text("缩放: %.1f px/方块", map.zoom());

    // 显示开关 + 选区模式 + 操作提示
    {
        bool grid = map.showGrid();
        if (ImGui::Checkbox("网格", &grid)) map.setShowGrid(grid);
        ImGui::SameLine();
        bool coords = map.showCoords();
        if (ImGui::Checkbox("坐标", &coords)) map.setShowCoords(coords);
        ImGui::SameLine();
        bool bio = map.showBiomeColors();
        if (ImGui::Checkbox("群系着色", &bio)) map.setShowBiomeColors(bio);
        ImGui::SameLine();
        ImGui::TextDisabled("选区模式:");
        auto modeBtn = [&](char const* label, MapView::SelMode m) {
            ImGui::SameLine();
            bool const active = map.selMode() == m;
            if (active) UiTheme::pushAccentButton();
            if (ImGui::Button(label)) map.setSelMode(m);
            if (active) UiTheme::popAccentButton();
        };
        modeBtn("新建", MapView::SelMode::Replace);
        modeBtn("加选", MapView::SelMode::Add);
        modeBtn("减选", MapView::SelMode::Subtract);
        if (hints::inlineDesc()) {
            ImGui::SameLine();
            ImGui::TextDisabled("右键拖动框选（Shift 加选 / Alt 减选）· 右键点选方块 · 双击右键选整区块 · Ctrl+右键多点 · 左键拖动平移 · 滚轮缩放");
        } else {
            ImGui::SameLine();
            hints::hintIcon(
                "鼠标：左键拖动平移；滚轮以鼠标为中心缩放；右键点选方块；右键双击选整区块；"
                "右键拖动框选（新建/加选/减选，Shift 临时加选 / Alt 临时减选）；Ctrl+右键多点选择。",
                "##mapMouseHint"
            );
        }
    }

    auto sel = map.selection();
    char const* modeName = map.selMode() == MapView::SelMode::Add      ? "加选"
                           : map.selMode() == MapView::SelMode::Subtract ? "减选"
                                                                         : "新建";
    if (sel.valid) {
        int const blocks = map.selectionBlocks();
        if (blocks >= 0) {
            ImGui::Text("选区（%s）：%d 格   X %d .. %d   Z %d .. %d", modeName, blocks, sel.x1, sel.x2, sel.z1, sel.z2);
        } else {
            ImGui::Text("选区（%s）：X %d .. %d   Z %d .. %d（区域较大）", modeName, sel.x1, sel.x2, sel.z1, sel.z2);
        }
    } else {
        if (hints::inlineDesc()) {
            ImGui::TextDisabled("尚未选区：右键拖动框选（当前模式「%s」，Shift 临时加选 / Alt 临时减选）；双击右键选整区块；Ctrl+右键逐个点多选（详见「关于」）。", modeName);
        } else {
            ImGui::TextDisabled("尚未选区");
            hints::tipLast("右键拖动框选（当前模式可切「新建/加选/减选」，Shift 临时加选 / Alt 临时减选）；双击右键选整区块；Ctrl+右键逐个点多选。");
        }
    }

    if (!world().inWorld) {
        ImGui::TextWrapped("尚未进入世界。");
        return;
    }

    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 size(avail.x, std::max(avail.y - 8.0f, 60.0f));
    ImVec2 canvasMin = ImGui::GetCursorScreenPos();
    // 用 InvisibleButton 捕获鼠标左键：左键拖拽平移地图时不会拖动整个窗口
    ImGui::InvisibleButton("##mapCanvas", size, ImGuiButtonFlags_MouseButtonLeft);
    ImVec2 canvasMax(canvasMin.x + size.x, canvasMin.y + size.y);
    bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

    map.drawCanvas(canvasMin, canvasMax, hovered);
}

void EditorWindow::drawInspectorTab() {
    BlockInspector::getInstance().draw();
}

void EditorWindow::drawAboutTab() {
    ImGui::TextUnformatted("BediEditor 1.3.1");
    ImGui::TextUnformatted("游戏内世界编辑器（LeviLamina Client），功能对齐 BedrockMap。");
    ImGui::Separator();

    if (ImGui::CollapsingHeader("界面与设置", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "「设置」页：深色 / 浅色模式（切换时整套配色约 0.25s 平滑渐变）、主题颜色（8 个预设 + 自定义取色，切换同样渐变）、"
            "字体大小（14–24 px，默认 18，松手后重建微软雅黑字体图集）、背景不透明度（30%%–100%%，作用于窗口 / 面板 / 弹窗 / 标题栏）、"
            "顶部导航栏样式（胶囊导航 / 经典页签）、页面描述模式（保留文字描述 / 精简为悬停提示）、提示框背景不透明度、群系列表高度、界面动画。"
            "设置即时生效并自动保存到 mods/BediEditor/ui.json。"
        );
        ImGui::TextWrapped(
            "页面描述：默认「精简为悬停提示」——隐藏各页/各设置项旁的大段说明文字，改为鼠标悬停相关控件或 “(?)” 图标时显示提示；"
            "“提示框背景不透明度”只影响悬停提示框（30%%–100%%，默认 96%%），不影响右键菜单/弹窗。切到「保留文字描述」则恢复原内联说明样式。"
        );
        ImGui::TextWrapped(
            "界面动画：可逐项开关——主题/主题色渐变、页面/窗口淡入、导航胶囊滑动、地图平滑缩放/跟随、选框流动虚线、「已修改」闪烁提示、NBT 树平滑滚动；"
            "总开关关闭时全部动画关闭（各分项状态保留）。"
        );
        ImGui::TextWrapped(
            "顶部导航栏：两种样式都支持「点击」或「按住鼠标左右拖动」切换页面；胶囊导航为圆角轨道 + 主题色胶囊高亮（高亮胶囊会滑动到新位置），"
            "经典页签为原 TabBar 风格（圆角上沿 + 主题色上划线）。页面切换时内容区域淡入（约 0.18s），不会瞬间硬切。"
        );
        ImGui::TextWrapped(
            "群系列表高度：在「群系」页拖动列表下方分隔条即可调整（80–600 px；双击恢复 180 px），也可在设置页「布局」里拖动滑块，值会随设置保存。"
        );
        ImGui::TextWrapped(
            "全部界面（地图工具栏、各功能页、NBT 树、设置页、关于页）的文字颜色/按钮/选中行/页签/提示色都跟随深色·浅色与主题色；"
            "地图画布本身保持暗色底图（避免浅色模式下地图对比度变差）。"
        );
    }

    if (ImGui::CollapsingHeader("数据源与线程模型", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "地图 / 方块信息读客户端区块缓存（已加载区块）；方块实体、实体、玩家 NBT 与区块 / HSA / 结构操作读单人内嵌服务端的副本。"
            "所有游戏数据都在游戏线程采集快照，UI 渲染线程只读快照；结构 / 区块 / HSA 的写操作在服务端线程分帧执行。"
            "实体 / 玩家 / 结构 / 区块 / HSA 编辑仅支持单人世界（联机只读）。"
        );
    }

    if (ImGui::CollapsingHeader("地图与选区", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "地图为 2D 俯视：地表色 = 方块顶面贴图平均色（从资源包读取贴图、按 alpha 加权求平均，缓存按贴图路径）"
            "× 群系染色（渲染器 tessellation tint；未就绪时回退制图地图色 getMapGrassColor 等）；"
            "贴图缺失的方块回退到游戏制图地图色（getMapColor / mMapColor × 群系色 / 中性灰）；水用群系水色；"
            "再叠加高度阴影（西北光源、树影）；玻璃 / 结构空位 / 屏障 / 传送门为透视方块，会看到下面一层；"
            "低缩放显示区块坐标且按缩放自动稀疏，高缩放显示区块 / 方块网格，区块边界略微加粗；"
            "鼠标悬停时左下角显示 (x, y, z)、群系、方块名。工具栏「网格 / 坐标 / 群系着色」可切换；"
            "群系着色用草地染色显示各群系分布，便于检查群系修改结果。贴图首次加载每帧最多 8 张，新区域会逐帧补齐。"
        );
        ImGui::TextWrapped(
            "鼠标：左键拖动 = 平移地图；滚轮 = 以鼠标为中心缩放；右键点方块 = 选中（黄框）；"
            "右键双击 = 快速选中该方块所在整个区块（16×16）；Ctrl+右键 = 多点选择（橙色标记，用于批量加 HSA 刷怪点）。"
        );
        ImGui::TextWrapped(
            "选区（PS 风格矩形选框工具）：工具栏「选区模式」= 新建（替换）/ 加选 / 减选；右键拖动即可框选，"
            "拖动中按住 Shift 临时加选、按住 Alt 临时减选（优先级高于模式按钮）。"
            "新建/加选用蓝色预览，减选用红色预览；拖拽中保留已提交选区的流动虚线；松开鼠标后只显示最终选区框——"
            "PS 风格黑白流动虚线框（加粗），同时保留多个加/减矩形操作（按顺序生效，后减的挖掉先加的）。"
            "结构导出/导入与区块 / HSA 使用选区外包框；群系修改使用精确的加 / 减选区。"
        );
    }

    if (ImGui::CollapsingHeader("区块与 HSA（结构刷怪点）", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "HSA（HardcodedSpawnArea，硬编码生成区域）是区块里记录结构刷怪范围的盒子，类型：1 下界要塞、2 沼泽小屋（女巫塔）、"
            "3 海底神殿、5 掠夺者前哨站。数据保存在 LevelDB 区块键 57（0x39）：[count:i32] + count×[minX,minY,minZ,maxX,maxY,maxZ:i32 + type:u8]。"
        );
        ImGui::TextWrapped(
            "1.21.10+ 游戏不再把 HSA 写进数据库（MCPE-182541），但「仍会读取数据库里的旧格式 HSA」用于结构刷怪——"
            "实测 BedrockMap 写入的 61 个 HSA 只存 DB（区块内存 mSpawningAreas 为空）就能正常刷女巫。"
            "所以本模组只写 LevelDB 的 57 号键（与 BedrockMap 数据格式一致），不写区块内存；读取优先 DB，其次区块内存（本次会话新生成、尚未写 DB 的结构）。"
        );
        ImGui::TextWrapped(
            "刷新点规则（实测）：取盒子中心 X/Z 那一列、在盒子 Y 范围内最高的可生成位置的西北角（女巫需要 2×2×2 空间且下方有可站方块）。"
            "因此盒子 Y 必须包含刷新点上方至少 2 格，且不能把更高的可站平台圈进来；刷新点的 X/Z = 盒子中心。"
        );
        ImGui::BulletText(
            "「在选中方块位置新增 HSA」：刷新点 = 选中方块上方 Y偏移 格（默认 +1，即方块顶面西北角），"
            "盒子为边长 2×半宽（默认 8 → 16×16×16）的立方体、以刷新点为中心；Y偏移 / 半宽可调。"
        );
        ImGui::BulletText(
            "「批量：给选区覆盖的区块加整区块 HSA」：X/Z 满区块、刷新点 = 区块中心列地表上方一格、Y 以刷新点为中心 ±半宽；"
            "可勾选「批量时替换该区块原有 HSA」。"
        );
        ImGui::BulletText(
            "地图 Ctrl+右键可多选方块（橙色标记，再点同一方块取消），「批量添加 HSA 到地图多选的方块」按当前类型 / 半宽 / Y偏移"
            "一次给多个位置加刷新点（按区块分组追加到各自区块的 HSA 列表）。"
        );
        ImGui::BulletText(
            "复制 / 粘贴区块默认同时复制 HSA：按区块内相对坐标搬到目标区块、替换目标原有 HSA（可取消「粘贴时同时复制 HSA」）；"
            "旧剪贴板文件无 HSA 信息时不改动目标 HSA；剪贴板文件 .bedichunk 也包含 HSA。"
        );
        ImGui::TextWrapped(
            "限制与生效：整区块批量加 HSA、区块复制 / 粘贴、结构导出 / 导入需要对应区块已在服务端加载（约玩家周围 10 区块）；"
            "单点 / 多点加 HSA 只写 DB、不要求区块已加载。HSA 写入后重载区块或重进游戏生效（写入成功后编辑器顶部会显示"
            "「退出重进后生效」提示）；读取结果会注明来源，「扫描附近 HSA」统计 LevelDB 与区块内存两种来源。"
        );
    }

    if (ImGui::CollapsingHeader("群系编辑", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "「群系」页：地图右键选方块自动显示当前群系（也可点「重新读取」）；在群系列表中搜索 / 选择目标群系（含草地染色色块）；"
            "框选区域后点「将选区群系改为目标群系」，把选区内每一列的整列群系（所有 Y）改为目标群系"
            "（与 BedrockMap 的 set biome 一致，洞穴等 3D 群系也会一起改）。"
        );
        ImGui::TextWrapped(
            "实现：已加载区块用游戏自己的 LevelChunk::_setBiome 修改内存群系（并回写 2D 群系数组、saveLiveChunk 存盘）；"
            "未加载区块直接解析 / 重写 LevelDB 的区块键 43（Data3D：512 字节高度图 + 3D 群系子区块，位压缩调色板）"
            "或 45（Data2D：高度图 + 256 字节群系）。已加载时优先走内存；勾选「同时修改未加载区块」才会改未加载区块，否则跳过。"
            "生效：服务器侧（刷怪 / 群系判定）立即生效；客户端地形颜色、雾气等渲染通常要重新加载区块或重进世界才更新。"
            "修改成功后编辑器顶部会显示「退出重进后生效」提示（离开世界自动清空，也可点「已重进/已重载」关闭）。"
            "地图悬停里的群系来自客户端区块数据，若未刷新可「刷新地图」或重进世界。"
        );
    }

    if (ImGui::CollapsingHeader("结构导出 / 导入", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "结构格式为基岩版 .mcstructure（format_version 1，含方块调色板与状态、方块实体、实体、structure_world_origin）；"
            "文件在 mods/BediEditor/structures/。导出范围为选区 X/Z + Y 上下限（上限约 40 万格）；导入按原尺寸放置、逐个写入（含空气→清空），"
            "耗时任务分帧执行并显示进度。导出 / 导入只支持服务端已加载区块（玩家周围约 10 区块）；"
            "导入前建议先用「区块」页签复制一份目标区块做备份。"
        );
    }

    if (ImGui::CollapsingHeader("实体 / 玩家 / NBT 编辑", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "实体列表为附近 64 格内实体（含玩家）；可传送 / 移除（玩家不可传送 / 移除）、编辑实体 / 玩家 NBT（树形编辑或 SNBT 文本）。"
            "玩家 NBT 直接写回服务端玩家实体，修改不当可能掉线 / 异常，改前可先导出备份；保存时游戏会规范化部分字段，回读可能与写入略有差异（正常）。"
            "NBT 树：右键点选 / 按住右键拖动多选，松开弹出菜单（复制 / 剪切 / 删除 / 粘贴 / 替换 / 导出片段 / 导入片段）；"
            "Byte 标签为数字输入框；「添加子标签…」可加任意类型子标签；片段保存在 mods/BediEditor/snippets/。"
            "建议在每次编辑前先点「重新读取」一次：NBT 可能被游戏或其它操作改动，用旧数据写入会覆盖这些改动；"
            "各 NBT 编辑界面（树形 / SNBT）顶部都有该提示。"
        );
        ImGui::TextWrapped(
            "NBT 快捷键（树形编辑面板聚焦、未在输入文本时生效）：Ctrl+Z 撤销、Ctrl+Y 或 Ctrl+Shift+Z 重做、"
            "Ctrl+C 复制、Ctrl+X 剪切、Ctrl+V 粘贴、Delete 删除；工具栏也有「撤销 / 重做」按钮（悬停显示将撤销的操作）。"
            "撤销最多保留 50 步，覆盖删除 / 粘贴 / 剪切 / 替换 / 添加子标签 / 导入片段与行内数值编辑。"
        );
        ImGui::TextWrapped(
            "粘贴规则：粘贴到 Compound 节点（或空白/根）= 按节点名写入子项（同名 key 覆盖）；"
            "粘贴到 List 节点 = 向列表末尾追加元素（要求与列表元素类型一致，不一致的项跳过并提示）；"
            "列表元素：若元素是 Compound/List 则粘贴进它内部，普通元素则追加到它所在的列表；"
            "粘贴到普通值节点 = 写入其父 Compound；来自列表的元素（#0、#1…）粘到 Compound 时命名为 element0、element1…。"
            "键盘 Ctrl+C 后直接 Ctrl+V：若当前目标正是刚复制的节点，则粘贴到其父级（同级新增 / 列表末尾追加，即复制一份）；"
            "Ctrl+X 剪切后直接 Ctrl+V 会放回原位置。"
        );
    }

    if (ImGui::CollapsingHeader("输入法与快捷键", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "编辑器打开期间会临时关闭输入法（ImGui 不支持中文输入法，否则字母会被输入法吞掉）；需要中文时请先在别处复制，"
            "再 Ctrl+V 粘贴到输入框。"
        );
        ImGui::TextWrapped(
            "快捷键：M 打开 / 关闭编辑器。地图：左键拖动平移、滚轮缩放、右键点选方块、右键双击选整区块、"
            "右键拖动框选（Shift 加选、Alt 减选）、Ctrl+右键多选。NBT 树：右键点选 / 按住右键拖动多选，松开弹出菜单。"
        );
    }

    if (ImGui::CollapsingHeader("参考与致谢", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "参考：bedrock-dev/BedrockMap（功能与格式）、bedrock-level（LevelDB / HSA / mcstructure 格式）、"
            "CoralFans-Dev/CoralMap（DX11 / ImGui 接入，CC0）、LeviLamina（加载器）。"
            "BediEditor 1.3.1，MIT 许可。"
        );
    }
}

} // namespace bedieditor
