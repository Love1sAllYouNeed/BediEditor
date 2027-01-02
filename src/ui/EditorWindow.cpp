#include "ui/EditorWindow.h"

#include "diag/Log.h"

#include "helper/InputHandler.h"
#include "ui/BiomePanel.h"
#include "ui/BlockInspector.h"
#include "ui/ChunkPanel.h"
#include "ui/EntityInspector.h"
#include "ui/InventoryEditor.h"
#include "ui/MapView.h"
#include "ui/NameSuggest.h"
#include "ui/PlayerPanel.h"
#include "ui/SettingsPanel.h"
#include "ui/StructurePanel.h"
#include "ui/UiHints.h"
#include "ui/UiLayout.h"
#include "ui/UiTheme.h"
#include "world/ChunkOps.h"
#include "world/WorldData.h"

#include <imgui.h>
#include <imgui_internal.h> // ImGuiItemFlags_Disabled：关闭淡出期间屏蔽交互但不额外压暗（BeginDisabled 会乘 DisabledAlpha）

#include <algorithm>
#include <cmath>

namespace bedieditor {

namespace {
constexpr float kOpenFadeSeconds  = 0.20f; // 打开淡入（界面动画开启时）
constexpr float kCloseFadeSeconds = 0.20f; // 关闭淡出（界面动画开启时）

// 关闭 / 切页 / 主窗口折叠时收尾：丢弃物品栏模态弹窗（InventoryEditor；否则可能残留在 OpenPopupStack
// 挡住输入）与自动补全浮层状态（NameSuggest）。两者均可重复调用。
void closeTransientEditors() {
    inv::close();
    suggest::reset();
}

// 仅可在渲染线程（EditorWindow::draw 内）调用：立即关闭当前所有 ImGui 弹窗（物品栏模态窗、NbtTreeView 的
// 右键菜单 / 小模态窗、下拉框等），避免编辑器关闭 / 切页 / 折叠后残留在 OpenPopupStack 里挡住输入。
// 物品栏弹窗被外部关闭后，InventoryEditor 下次 draw() 会检测到弹窗已不存在并自行 resetAll。
void closeOpenPopups() {
    if (!ImGui::GetCurrentContext()) return;
    ImGuiContext& g = *GImGui;
    if (g.OpenPopupStack.Size > 0) ImGui::ClosePopupToLevel(0, false);
}
} // namespace

EditorWindow& EditorWindow::getInstance() {
    static EditorWindow instance;
    return instance;
}

void EditorWindow::setOpen(bool open) {
    if (open) {
        if (mOpen) {
            // 已经打开（含正在播放关闭淡出 / 等待收尾帧）：取消关闭、保持打开；不重置地图视图
            // （只有真正从关闭→打开才 resetView）
            if (mClosing) {
                float const elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - mCloseStart).count();
                float const c       = std::clamp(elapsed / kCloseFadeSeconds, 0.0f, 1.0f);
                mResumeT            = c * c * (3.0f - 2.0f * c); // 从当前淡出进度平滑淡回（与关闭淡出同一曲线）
                mClosing            = false;
                mCloseStart         = {};
            }
            mFlushClosePending = false; // 取消等待中的收尾帧
            return;
        }
        mOpen       = true;
        mClosing    = false;
        mFlushClosePending = false;
        mOpening    = true;
        mResumeT    = 0.0f;
        mCloseStart = {};
        MapView::getInstance().resetView();
        return;
    }

    // 关闭请求（X / Esc / 快捷键共用）：动画开启时先播放淡出；动画关闭时立即关闭（与原行为一致）。
    // 物品栏模态弹窗（InventoryEditor）必须在关闭时丢弃，否则会残留在 OpenPopupStack 挡住输入。
    if (!mOpen || mClosing || mFlushClosePending) return;
    InputHandler::cancelKeyCapture(); // 关闭时取消「更改快捷键」捕获（X 关闭路径同样生效）
    bool const invWasOpen = inv::isOpen(); // 关闭前是否开着物品栏弹窗（决定动画关闭时是否需要收尾帧）
    closeTransientEditors();
    mResumeT = 0.0f;
    if (UiTheme::getInstance().animPage()) {
        mClosing    = true;
        mOpening    = false;
        mCloseStart = std::chrono::steady_clock::now();
    } else if (invWasOpen) {
        // 动画关闭但物品栏模态弹窗还开着：下一帧仍绘制页面内容（NbtTreeView/inv::draw 会真正关闭弹窗），
        // 该帧结束后再真正关闭；视觉上仍是立即关闭（不淡出）。
        mFlushClosePending = true;
    } else {
        finalizeClose();
    }
}

void EditorWindow::finalizeClose() {
    mOpen              = false;
    mClosing           = false;
    mFlushClosePending = false;
    mOpening           = false;
    mResumeT           = 0.0f;
    mMainScroll.cancel();
    closeTransientEditors(); // 兜底：丢弃物品栏弹窗 / 自动补全状态（可重复调用）
    InputHandler::cancelKeyCapture();
    InputHandler::restoreMouseState(); // 鼠标状态在关闭真正完成时恢复（淡出期间仍保持打开状态）
}

void EditorWindow::draw() {
    UiTheme&    theme = UiTheme::getInstance();
    float const now   = static_cast<float>(ImGui::GetTime());

    if (!mOpen) {
        smooth::gBlockScroll = false;
        mMainVisiblePrev     = false;
        return;
    }

    // 关闭淡出 / 收尾帧期间屏蔽所有平滑滚动（含页面内列表等子窗口）；函数结束 / 提前返回时由 guard 复位
    struct ScrollBlockGuard {
        ~ScrollBlockGuard() { smooth::gBlockScroll = false; }
    } scrollBlockGuard;
    bool const flushPendingAtStart = mFlushClosePending;
    bool const closingAtStart      = mClosing || flushPendingAtStart;
    smooth::gBlockScroll = closingAtStart;
    if (closingAtStart) closeOpenPopups(); // 关闭 / 收尾帧：立即清掉弹窗，避免页面不再绘制后残留

    // 打开动画起点：setOpen(true) 只置 mOpening，这里在渲染线程取 ImGui 时间
    if (mOpening) {
        mOpening  = false;
        mOpenTime = now;
        mPageFade = theme.animPage() ? 0.0f : 1.0f; // 内容区也做淡入（覆盖地图画布/子窗口等自绘内容；窗口框架由 style.Alpha 淡入）
        mMainScroll.cancel();
    }
    // 关闭淡出中途被取消（M / 快捷键重新打开）：从当前淡出进度平滑淡回，样式 alpha 与内容前景层都连续
    if (!mClosing && mResumeT > 0.0f) {
        float const c = std::clamp(mResumeT, 0.0f, 1.0f);
        float const t = 1.0f - std::cbrt(c); // 与打开淡入 / 页面淡入的 easeOutCubic 互逆
        mOpenTime     = now - t * kOpenFadeSeconds;
        mPageFade     = t;
        mResumeT      = 0.0f;
    }

    // 关闭淡出：按真实时间计算进度（setOpen(false) 可能在游戏线程的事件回调里触发）
    float closeT = 0.0f;
    if (mClosing) {
        if (!theme.animPage()) { // 淡出途中关闭动画：立即关闭（正常路径不会走到）
            closeOpenPopups();
            finalizeClose();
            return;
        }
        float const elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - mCloseStart).count();
        closeT = std::clamp(elapsed / kCloseFadeSeconds, 0.0f, 1.0f);
        if (closeT >= 1.0f) {
            closeOpenPopups();
            finalizeClose();
            return;
        }
    }

    ensureTabs();

    // 窗口淡入 / 淡出：动画开启时打开约 0.20s 淡入、关闭约 0.20s 淡出；动画关闭时直接到位
    float const closeEase = closeT * closeT * (3.0f - 2.0f * closeT); // smoothstep
    float       openA     = 1.0f;
    if (mClosing) {
        openA = 1.0f - closeEase;
    } else if (theme.animPage()) {
        float const t = std::clamp((now - mOpenTime) / kOpenFadeSeconds, 0.0f, 1.0f);
        openA         = 1.0f - std::pow(1.0f - t, 3.0f); // easeOutCubic
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, openA);

    // 主窗口位置/大小：从 ui.json 恢复（钳制在当前视口内，避免换分辨率后窗口跑到屏幕外）；首次/未保存时用默认 820×600
    {
        UiTheme& winTheme = UiTheme::getInstance();
        auto&    ws       = winTheme.settings();
        if (ws.winGeomSet) {
            ImVec2 const vpPos  = ImGui::GetMainViewport()->WorkPos;
            ImVec2 const vpSize = ImGui::GetMainViewport()->WorkSize;
            float const  w      = std::clamp(ws.winW, 520.0f, std::max(520.0f, vpSize.x - 20.0f));
            float const  h      = std::clamp(ws.winH, 380.0f, std::max(380.0f, vpSize.y - 20.0f));
            float const  x      = std::clamp(ws.winX, vpPos.x - w + 160.0f, vpPos.x + std::max(0.0f, vpSize.x - 160.0f));
            float const  y      = std::clamp(ws.winY, vpPos.y, vpPos.y + std::max(0.0f, vpSize.y - 80.0f));
            ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_FirstUseEver);
        } else {
            ImGui::SetNextWindowSize(ImVec2(820, 600), ImGuiCond_FirstUseEver);
        }
    }

    // 主窗口内容平滑滚动（设置/关于等页面）：在 Begin 前决定本帧位置。
    //  - 仅当上一帧滚轮落在主窗口自身（非列表等子窗口）时接管；地图画布上的滚轮只用于缩放（mMapCanvasHovered）。
    //  - 关闭淡出 / 收尾帧中冻结滚动（hold），避免关闭期间内容跟着滚轮动。
    {
        if (closingAtStart) {
            ImGuiIO& io    = ImGui::GetIO();
            io.MouseWheel  = 0.0f;
            io.MouseWheelH = 0.0f;
        }
        ImGuiIO const& io      = ImGui::GetIO();
        bool const     blocked = smooth::wheelBlocked();
        // excludeChildAreas=true：滚轮落在群系 / HSA 等子列表上时主窗口不接管（避免同时滚动）
        if (closingAtStart) mMainScroll.preBegin(0.0f, true, true, true);
        else mMainScroll.preBegin(io.MouseWheel, blocked, false, true);
    }

    // 用局部变量接 X：关闭统一走 setOpen(false)（动画开启时先淡出；mOpen 在淡出期间保持 true）
    bool windowOpen = true;
    bool visible    = ImGui::Begin("BediEditor - 世界编辑器", &windowOpen, ImGuiWindowFlags_MenuBar);
    if (!windowOpen && !mClosing) setOpen(false); // 点 X：开始关闭淡出 / 立即关闭 / 收尾帧
    mMainScroll.postBegin();
    mMapCanvasHovered = false;

    // 主窗口折叠（进入不可见的那一帧，只做一次）：关闭残留弹窗并丢弃依附于主窗口页面的物品栏弹窗与补全状态。
    // 不每帧清理：主窗口折叠时独立窗口仍可正常使用（其下拉菜单 / 物品栏弹窗不应被反复关闭）。
    if (!visible && mMainVisiblePrev) {
        closeOpenPopups();
        closeTransientEditors();
    }
    mMainVisiblePrev = visible;

    // 点 X 可能在本帧刚开始淡出 / 收尾帧：同步屏蔽子列表的平滑滚动；关闭期间清空滚轮输入，
    // 避免页面内列表 / NBT 树 / 地图等自绘内容在关闭中响应滚轮（交互已由 ImGuiItemFlags_Disabled 屏蔽）。
    bool const blockNow = mClosing || mFlushClosePending;
    smooth::gBlockScroll = blockNow;
    if (blockNow) {
        closeOpenPopups();
        ImGuiIO& io     = ImGui::GetIO();
        io.MouseWheel   = 0.0f;
        io.MouseWheelH  = 0.0f;
    }

    ImVec2 winGeomPos{}, winGeomSize{};
    if (visible) {
        winGeomPos  = ImGui::GetWindowPos();
        winGeomSize = ImGui::GetWindowSize();
    }

    // 主窗口不可见（折叠）时跳过本帧主窗口内容；独立页签窗口仍在下面继续绘制
    if (visible) {
        bool const fadeClosing = blockNow;
        // 关闭淡出 / 收尾帧期间屏蔽主窗口交互（X 在标题栏，重按会被忽略）。
        // 用 ImGuiItemFlags_Disabled 而不是 BeginDisabled：后者会把样式 alpha 再乘 DisabledAlpha，导致淡出开头突然压暗。
        if (fadeClosing) ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);

        if (ImGui::BeginMenuBar()) {
            ImGui::TextUnformatted("BediEditor 1.9.4");
            ImGui::EndMenuBar();
        }

        // 应用准星方块快照（与当前页签无关）
        MapView::getInstance().applyCrosshairSnapshot();

        // HSA / 群系修改后的「退出重进后生效」提示（跨页签一直显示，离开世界自动清空）
        {
            std::string const hint = ops::reloadHint();
            if (!hint.empty()) {
                // 提示过长时自动换行（宽度 = 可用宽度 − 右侧按钮），按钮贴右；长群系中文名/英文 ID 不再被截断
                float const startX = ImGui::GetCursorPosX();
                float const rightX = startX + ImGui::GetContentRegionAvail().x;
                float const btnW   = ImGui::CalcTextSize("已重进/已重载").x + ImGui::GetStyle().FramePadding.x * 2.0f + 8.0f;
                float const wrapX  = std::max(startX + 120.0f, rightX - btnW - 6.0f);
                ImGui::PushStyleColor(ImGuiCol_Text, UiTheme::getInstance().warnText());
                ImGui::PushTextWrapPos(wrapX);
                ImGui::TextUnformatted(("提示：" + hint).c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                ImGui::SameLine(std::max(startX, rightX - btnW));
                if (ui::SmallButton("已重进/已重载")) ops::clearReloadHint();
                ImGui::Separator();
            }
        }

        // 顶部导航栏（经典页签：可拖动排序 / 拖出独立窗口 / 拖回合并；胶囊导航：点击或按住拖动切换）
        drawNavBar();
        syncActivePage();

        // 当前页面 + 页面切换淡入（关闭淡出 / 收尾帧时不再叠加页面淡入）
        ImVec2 const contentTop = ImGui::GetCursorScreenPos();
        drawPage();
        if (!blockNow) drawPageFadeOverlay(contentTop.x, contentTop.y);

        // 记录主窗口平滑滚动所需状态：仅主窗口自身悬停（不含子窗口 / 地图画布）才接管滚轮
        bool const mainHovered = !blockNow && !mMapCanvasHovered
                              && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        mMainScroll.postContent(mainHovered, ImGui::GetScrollMaxY(), false); // 主窗口自身不登记为“子列表滚动区域”

        if (fadeClosing) ImGui::PopItemFlag();
    }

    ImGui::End();
    ImGui::PopStyleVar();

    // 主窗口位置/大小持久化：拖动/缩放后写入 ui.json（UiTheme::commit 带 600ms 防抖；关闭游戏时 flush 落盘）。
    // 关闭淡出 / 收尾帧期间不写，避免关闭中被拖动/缩放时覆盖已保存的几何；立即关闭时保持原行为（保存当前几何）。
    if (visible && !blockNow && winGeomSize.x > 100.0f && winGeomSize.y > 100.0f) {
        UiTheme& geomTheme = UiTheme::getInstance();
        auto&    gs        = geomTheme.settings();
        bool const changed = !gs.winGeomSet
                          || std::fabs(gs.winX - winGeomPos.x) > 0.5f
                          || std::fabs(gs.winY - winGeomPos.y) > 0.5f
                          || std::fabs(gs.winW - winGeomSize.x) > 0.5f
                          || std::fabs(gs.winH - winGeomSize.y) > 0.5f;
        if (changed) {
            gs.winGeomSet = true;
            gs.winX       = winGeomPos.x;
            gs.winY       = winGeomPos.y;
            gs.winW       = winGeomSize.x;
            gs.winH       = winGeomSize.y;
            geomTheme.commit();
        }
    }

    // 独立页签窗口 + 前景层（拖动幽灵 / 合并收窗动画 / 提示）。主窗口折叠时独立窗口仍显示。
    // 关闭淡出 / 收尾帧期间：独立窗口同样应用淡出 alpha 并屏蔽交互；随后由前景关闭遮罩统一盖住自绘内容。
    {
        TabManager::Style const st = tabStyle();
        bool const blockDetached = mClosing || mFlushClosePending;
        if (blockDetached) {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, openA);
            ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
        }
        mTabs.drawDetachedWindows(st, [this](int page) { drawPageContent(page); });
        mTabs.drawOverlay(st);
        if (blockDetached) {
            ImGui::PopItemFlag();
            ImGui::PopStyleVar();
        }
        if (mTabs.takeDirty()) syncTabsSettings();

        if (mClosing) {
            drawCloseOverlay(closeEase, winGeomPos, winGeomSize);
            float const elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - mCloseStart).count();
            if (elapsed >= kCloseFadeSeconds) {
                closeOpenPopups(); // 收尾：避免最后一帧内容又打开/残留弹窗
                finalizeClose();
            }
        } else if (mFlushClosePending) {
            // 动画关闭 + 物品栏弹窗收尾帧：本帧页面内容（含 NbtTreeView/inv::draw）已绘制，弹窗已关闭，现在真正关闭
            closeOpenPopups();
            mFlushClosePending = false;
            finalizeClose();
        }
    }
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

void EditorWindow::ensureTabs() {
    if (mTabsInited) return;
    UiTheme& theme = UiTheme::getInstance();
    auto&    s     = theme.settings();
    mTabs.init(kPageCount, kPageNames);
    mTabs.setLogger([](char const* s) { diag::log("Tabs: %s", s); });
    TabManager::State st;
    st.order  = s.tabOrder;
    st.active = s.activeTab;
    for (auto const& d : s.detachedTabs) {
        TabManager::WindowState w;
        w.page = d.page;
        w.x    = d.x;
        w.y    = d.y;
        w.w    = d.w;
        w.h    = d.h;
        w.pos  = d.pos;
        st.detached.push_back(w);
    }
    mTabs.setState(st);
    bool changed = false;
    if (s.navStyle == UiTheme::kNavStylePill && !s.detachedTabs.empty()) {
        // 胶囊导航不支持独立窗口：载入时直接合并
        mTabs.dockAll();
        changed = true;
    }
    mPage         = mTabs.activePage();
    mLastNavStyle = s.navStyle;
    mTabsInited   = true;
    if (changed) syncTabsSettings();
}

TabManager::Style EditorWindow::tabStyle() const {
    UiTheme&          theme = UiTheme::getInstance();
    TabManager::Style st;
    st.accent          = theme.accent();
    st.animNav         = theme.animNav();
    st.animPage        = theme.animPage();
    st.dt              = theme.dt();
    st.mainWindowTitle = "BediEditor - 世界编辑器";
    return st;
}

void EditorWindow::syncTabsSettings() {
    UiTheme& theme = UiTheme::getInstance();
    auto&    s     = theme.settings();
    auto     st    = mTabs.state();
    s.tabOrder     = st.order;
    s.activeTab    = std::max(0, st.active);
    s.detachedTabs.clear();
    for (auto const& w : st.detached) {
        DetachedTabSetting d;
        d.page = w.page;
        d.x    = w.x;
        d.y    = w.y;
        d.w    = w.w;
        d.h    = w.h;
        d.pos  = w.pos;
        s.detachedTabs.push_back(d);
    }
    theme.commit();
}

void EditorWindow::syncActivePage() {
    int const ap = mTabs.activePage();
    if (ap == mPage) return;
    mPage     = ap;
    mPageFade = UiTheme::getInstance().animPage() ? 0.0f : 1.0f;
    closeOpenPopups();       // 切页：关闭旧页残留的弹窗（物品栏模态窗 / 右键菜单 / 下拉框等）
    closeTransientEditors(); // 切页：丢弃物品栏模态弹窗 / 自动补全浮层状态（它们依附于旧页的 NbtTreeView）
    mMainScroll.cancel();    // 切换页面：中止上一页的平滑滚动，避免用旧页面的滚动量/最大滚动量
}

void EditorWindow::resetTabLayout() {
    if (!mTabsInited) return;
    mTabs.resetLayout();
    mPillInit = false;
    for (float& t : mPillHoldT) t = 0.0f;
    syncTabsSettings();
    syncActivePage();
    // 主窗口置前，确保能看到恢复后的页签栏与内容
    ImGui::SetWindowFocus("BediEditor - 世界编辑器");
}

void EditorWindow::drawPage() {
    if (mPage < 0) {
        ui::TextDisabled("所有页签都已分离到独立窗口。把独立窗口的页签或标题栏拖回主窗口即可合并。");
        return;
    }
    drawPageContent(mPage);
}

void EditorWindow::drawPageContent(int page) {
    switch (page) {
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

// 关闭淡出：前景层用窗口背景色（随 closeEase 0→1 增加 alpha）盖住主窗口与独立窗口——地图画布、预览框等
// 自绘内容不受 ImGui style.Alpha 影响，必须由前景层覆盖；窗口框架 / 标题栏 / 控件由 style.Alpha 淡出。
// 到达 1 时由调用方 finalizeClose() 收尾（mOpen=false、恢复鼠标状态）。
void EditorWindow::drawCloseOverlay(float alpha, ImVec2 mainPos, ImVec2 mainSize) {
    if (alpha <= 0.0f) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl) return;

    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    bg.w *= alpha;
    ImU32 const col      = ImGui::GetColorU32(bg);
    float const rounding = ImGui::GetStyle().WindowRounding;
    if (mainSize.x > 1.0f && mainSize.y > 1.0f) {
        dl->AddRectFilled(mainPos, ImVec2(mainPos.x + mainSize.x, mainPos.y + mainSize.y), col, rounding);
    }
    // 独立窗口同样覆盖（其页面内容也可能是自绘地图）；合并 / 拖动幽灵已由 drawOverlay 绘制，在这之后统一盖住
    for (int page = 0; page < mTabs.pageCount(); ++page) {
        if (!mTabs.isDetached(page)) continue;
        TabManager::Rect const r = mTabs.detachedWindowRect(page);
        if (r.x1 - r.x0 > 1.0f && r.y1 - r.y0 > 1.0f) {
            dl->AddRectFilled(ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), col, rounding);
        }
    }
}

void EditorWindow::drawNavBar() {
    UiTheme& theme = UiTheme::getInstance();
    // 切换导航样式时：胶囊→重新对齐胶囊动画；切到胶囊时自动把所有独立窗口合并回主窗口
    if (mLastNavStyle != theme.settings().navStyle) {
        mLastNavStyle = theme.settings().navStyle;
        mPillInit     = false;
        for (float& t : mPillHoldT) t = 0.0f;
        if (theme.settings().navStyle == UiTheme::kNavStylePill) {
            bool anyDetached = false;
            for (int p = 0; p < kPageCount; ++p) {
                if (mTabs.isDetached(p)) {
                    anyDetached = true;
                    break;
                }
            }
            if (anyDetached) {
                mTabs.dockAll();
                mTabs.resetTabAnim();
                syncTabsSettings();
                syncActivePage();
            }
        } else {
            // 从胶囊切回经典：页签直接到位，不播放滑动
            mTabs.resetTabAnim();
        }
    }
    if (theme.settings().navStyle == UiTheme::kNavStylePill) {
        drawPillNav();
    } else {
        ImVec2 const wp = ImGui::GetWindowPos();
        ImVec2 const ws = ImGui::GetWindowSize();
        mTabs.drawMainStrip(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), tabStyle());
    }
}

// 胶囊导航：圆角轨道 + 主题色胶囊高亮（类似现代设置页的顶部导航），支持点击 / 按住左右拖动切换。
// 胶囊模式保持原行为，不支持页签拖动排序 / 拖出独立窗口；页签顺序沿用经典模式里调整后的顺序。
void EditorWindow::drawPillNav() {
    UiTheme&  theme = UiTheme::getInstance();
    int const n     = mTabs.orderCount();
    if (n <= 0) return;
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

    int pages[kPageCount] = {};
    for (int i = 0; i < n; ++i) pages[i] = mTabs.orderAt(i);

    // 标签宽度：自然宽度 + 均匀分散（类似参考图）；窗口过窄时压缩内边距
    float pad = 11.0f * sc;
    float widths[kPageCount] = {};
    float sumW = 0.0f;
    auto  compute = [&]() {
        sumW = 0.0f;
        for (int i = 0; i < n; ++i) {
            widths[i] = ImGui::CalcTextSize(kPageNames[pages[i]]).x + pad * 2.0f;
            sumW += widths[i];
        }
    };
    float const innerW = trackW - inset * 2.0f;
    compute();
    float gap = 2.0f;
    if (sumW + gap * (n - 1) > innerW) {
        pad = 6.0f;
        compute();
    }
    if (sumW + gap * (n - 1) > innerW) {
        gap = 0.0f;
        pad = 4.0f;
        compute();
    }
    float const extra = innerW - sumW - gap * (n - 1);
    if (extra > 0.0f && n > 1) gap = std::min(48.0f, gap + extra / (n - 1));
    float const totalW = sumW + gap * (n - 1);
    float       x      = p0.x + inset + std::max(0.0f, (innerW - totalW) * 0.5f);
    float       rectX[kPageCount] = {};
    for (int i = 0; i < n; ++i) {
        rectX[i] = x;
        x += widths[i] + gap;
    }

    // 命中：悬停 / 按住拖动（按下即切换，拖动经过其他项也切换）
    bool const hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    float const mx = ImGui::GetIO().MousePos.x;
    int const idx  = hot ? navHitTest(mx, rectX, widths, gap, n, true) : -1;
    if (ImGui::IsItemActive() && idx >= 0) mTabs.selectPage(pages[idx]);

    int activePos = 0;
    for (int i = 0; i < n; ++i) {
        if (pages[i] == mTabs.activePage()) {
            activePos = i;
            break;
        }
    }
    int const hoverIdx = (hot && idx >= 0 && idx != activePos) ? idx : -1;

    // 按住某项时轻微放大（0→1 平滑动画；界面动画关闭时立即到位）
    int const heldIdx = (ImGui::IsItemActive() && idx >= 0) ? idx : -1;
    {
        bool const  anim = theme.animNav();
        float const k    = 1.0f - std::exp(-theme.dt() * 20.0f);
        for (int i = 0; i < n; ++i) {
            float const target = (i == heldIdx) ? 1.0f : 0.0f;
            float&      t      = mPillHoldT[i];
            if (!anim) {
                t = target;
            } else {
                t += (target - t) * k;
                if (std::fabs(target - t) < 0.01f) t = target;
            }
        }
    }
    float const holdT = (heldIdx >= 0 && heldIdx < n) ? mPillHoldT[heldIdx] : 0.0f;

    // 胶囊滑动动画
    float const targetX = rectX[activePos];
    float const targetW = widths[activePos];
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
    // 当前胶囊：阴影 + 主题色填充；按住时整体轻微放大（宽度约 +10%、上下各 +2.4px）
    float const  growW  = mPillW * 0.10f * holdT * 0.5f;
    float const  growH  = 2.4f * holdT;
    float const  pillR2 = pillR + growH;
    ImVec2 const pMin(mPillX - growW, pillY0 - growH);
    ImVec2 const pMax(mPillX + mPillW + growW, pillY1 + growH);
    dl->AddRectFilled(ImVec2(pMin.x, pMin.y + 1.5f + 0.8f * holdT), ImVec2(pMax.x, pMax.y + 1.5f + 0.8f * holdT), ImGui::GetColorU32(ImVec4(0, 0, 0, (theme.dark() ? 0.35f : 0.18f) + 0.10f * holdT)), pillR2);
    dl->AddRectFilled(pMin, pMax, ImGui::GetColorU32(theme.accent()), pillR2);

    // 文字
    ImFont* const font         = ImGui::GetFont();
    ImVec4 const  textOnAccent = theme.accentText();
    ImVec4        textIdle     = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    textIdle.w                 = 0.62f;
    ImVec4 const  textHover    = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    for (int i = 0; i < n; ++i) {
        char const* label = kPageNames[pages[i]];
        float const scale = 1.0f + 0.075f * mPillHoldT[i]; // 按住的一项文字轻微放大
        ImVec2 const ts   = ImGui::CalcTextSize(label);
        ImVec2 const tp(rectX[i] + (widths[i] - ts.x * scale) * 0.5f, p0.y + (trackH - ts.y * scale) * 0.5f);
        ImVec4 const tc = (i == activePos) ? textOnAccent : (i == hoverIdx ? textHover : textIdle);
        dl->AddText(font, fontSz * scale, tp, ImGui::GetColorU32(tc), label);
    }
    ImGui::Dummy(ImVec2(0.0f, 3.0f * sc)); // 与内容区间距
}

void EditorWindow::drawSettingsTab() { SettingsPanel::getInstance().draw(); }

void EditorWindow::drawMapTab() {
    MapView& map = MapView::getInstance();
    bool const        swapMapBtn = UiTheme::getInstance().settings().swapMapButtons;
    char const* const selBtn     = swapMapBtn ? "左键" : "右键";
    char const* const panBtn     = swapMapBtn ? "右键" : "左键";

    bool follow = map.follow();
    if (ui::Checkbox("跟随玩家", &follow)) map.setFollow(follow);
    ImGui::SameLine();
    if (ui::Button("回到玩家")) map.resetView();
    ImGui::SameLine();
    if (ui::Button("刷新地图")) map.requestFullRescan();
    ImGui::SameLine();
    if (ui::Button("准星方块")) map.selectCrosshairBlock();
    ImGui::SameLine();
    if (ui::Button("清除选区")) map.clearSelection();
    ImGui::SameLine();
    {
        int const multiN = map.multiCount();
        if (multiN > 0) {
            char lbl[40];
            std::snprintf(lbl, sizeof(lbl), "清除多选 (%d)", multiN);
            if (ui::Button(lbl)) map.clearMulti();
            hints::tipLast("一键清除地图上全部橙色多选方块（Ctrl+右键单击切换 / Ctrl+右键拖动连续多选；用于批量加 HSA 刷怪点）");
        } else {
            ImGui::BeginDisabled();
            ui::Button("清除多选");
            ImGui::EndDisabled();
            hints::tipLast("当前没有多选方块：在地图上 Ctrl+右键单击切换、Ctrl+右键拖动连续添加（橙色点），再点此按钮一键清除");
        }
    }
    ImGui::SameLine();
    ui::Text("缩放: %.1f px/方块", map.zoom());

    // 显示开关 + 选区模式 + 操作提示（按钮/复选框自动换行）
    {
        bool grid = map.showGrid();
        if (ui::Checkbox("网格", &grid)) map.setShowGrid(grid);
        ImGui::SameLine();
        bool coords = map.showCoords();
        if (ui::Checkbox("坐标", &coords)) map.setShowCoords(coords);
        ImGui::SameLine();
        bool bio = map.showBiomeColors();
        if (ui::Checkbox("群系着色", &bio)) map.setShowBiomeColors(bio);
        ImGui::SameLine();
        bool loadRng = map.showLoadRange();
        if (ui::Checkbox("加载范围", &loadRng)) map.setShowLoadRange(loadRng);
        hints::tipLast(
            "在地图上标出玩家可加载 / 可编辑的区块（服务端已加载，以玩家为中心；范围随玩家位置与模拟/渲染距离设置变化，参考 MCWiki）。\n"
            "范围外区块无法修改群系；仅按实际已加载区块标出，不做任何内存强制加载/覆写。"
        );
        ImGui::SameLine();
        ui::TextDisabled("选区模式:");
        auto modeBtn = [&](char const* label, MapView::SelMode m) {
            ImGui::SameLine();
            bool const active = map.selMode() == m;
            if (active) UiTheme::pushAccentButton();
            if (ui::Button(label)) map.setSelMode(m);
            if (active) UiTheme::popAccentButton();
        };
        modeBtn("新建", MapView::SelMode::Replace);
        modeBtn("加选", MapView::SelMode::Add);
        modeBtn("减选", MapView::SelMode::Subtract);
        if (hints::inlineDesc()) {
            ImGui::SameLine();
            char hint[420];
            std::snprintf(
                hint,
                sizeof(hint),
                "%s拖动框选（Shift 加选 / Alt 减选）· Ctrl+%s拖动多选方块（橙色点）· %s点选/双击选整区块/Ctrl+%s单击多点 · "
                "Ctrl+Shift/Alt+%s按住选区拖动移动选区 · %s拖动平移 · 滚轮缩放",
                selBtn, selBtn, selBtn, selBtn, selBtn, panBtn
            );
            ui::TextDisabled("%s", hint);
        } else {
            ImGui::SameLine();
            char hint[768];
            std::snprintf(
                hint,
                sizeof(hint),
                "鼠标：%s拖动平移；滚轮以鼠标为中心缩放；%s点选方块；%s双击选整区块；"
                "%s拖动框选（新建/加选/减选，Shift 临时加选 / Alt 临时减选）；"
                "Ctrl+%s单击切换多点 / Ctrl+%s拖动连续多选方块（橙色点，不再加选框；Ctrl+Shift/Alt+%s拖动（未按在选区上）仍为加/减选框）；"
                "Ctrl+Shift 或 Ctrl+Alt + %s按住选区拖动 = 整体移动选区（不改变形状，边框加粗发光）。"
                "（设置「地图操作」可左右键互换，仅地图内生效）",
                panBtn, selBtn, selBtn, selBtn, selBtn, selBtn, selBtn, selBtn
            );
            ui::wrapIfNeeded(ImGui::CalcTextSize("(?)").x + 4.0f);
            hints::hintIcon(hint, "##mapMouseHint");
        }
    }

    auto sel = map.selection();
    char const* modeName = map.selMode() == MapView::SelMode::Add      ? "加选"
                           : map.selMode() == MapView::SelMode::Subtract ? "减选"
                                                                         : "新建";
    if (sel.valid) {
        int const blocks = map.selectionBlocks();
        if (blocks >= 0) {
            ui::Text("选区（%s）：%d 格   X %d .. %d   Z %d .. %d", modeName, blocks, sel.x1, sel.x2, sel.z1, sel.z2);
        } else {
            ui::Text("选区（%s）：X %d .. %d   Z %d .. %d（区域较大）", modeName, sel.x1, sel.x2, sel.z1, sel.z2);
        }
    } else {
        if (hints::inlineDesc()) {
            ui::TextDisabled("尚未选区：%s拖动框选（当前模式「%s」，Shift 临时加选 / Alt 临时减选）；Ctrl+%s单击切换多选 / 拖动连续多选方块（橙色点）；双击%s选整区块；Ctrl+Shift/Alt+%s按住选区拖动可移动选区；加选框用加选模式 / Shift+%s拖动 / Ctrl+Shift+%s拖动（未按在选区上）；详见「关于」。", selBtn, modeName, selBtn, selBtn, selBtn, selBtn, selBtn);
        } else {
            ui::TextDisabled("尚未选区");
            char tip[480];
            std::snprintf(
                tip,
                sizeof(tip),
                "%s拖动框选（当前模式可切「新建/加选/减选」，Shift 临时加选 / Alt 临时减选）；Ctrl+%s单击切换多选 / 拖动连续多选方块（橙色点，不再加选框）；双击%s选整区块；Ctrl+Shift/Alt+%s按住选区拖动 = 整体移动选区（不改变形状）；加选框用加选模式 / Shift+%s拖动 / Ctrl+Shift+%s拖动（未按在选区上）。",
                selBtn, selBtn, selBtn, selBtn, selBtn, selBtn
            );
            hints::tipLast(tip);
        }
    }

    if (!world().inWorld) {
        ImGui::TextWrapped("尚未进入世界。");
        return;
    }

    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 size(avail.x, std::max(avail.y - 8.0f, 60.0f));
    ImVec2 canvasMin = ImGui::GetCursorScreenPos();
    // 用 InvisibleButton 捕获鼠标按键（左右都捕获，兼容「地图左右键互换」）：拖拽地图/框选时不会拖动整个窗口
    ImGui::InvisibleButton("##mapCanvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    ImVec2 canvasMax(canvasMin.x + size.x, canvasMin.y + size.y);
    bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    mMapCanvasHovered = hovered; // 地图画布滚轮只缩放地图，不滚主窗口

    map.drawCanvas(canvasMin, canvasMax, hovered);
}

void EditorWindow::drawInspectorTab() {
    BlockInspector::getInstance().draw();
}

void EditorWindow::drawAboutTab() {
    ImGui::TextUnformatted("BediEditor 1.9.4");
    ImGui::TextUnformatted("游戏内世界编辑器（LeviLamina Client），功能对齐 BedrockMap。");
    ImGui::Separator();

    if (ImGui::CollapsingHeader("界面与设置", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "「设置」页：深色 / 浅色模式（切换时整套配色约 0.25s 平滑渐变）、主题颜色（8 个预设 + 自定义取色，切换同样渐变）、"
            "字体大小（14–24 px，默认 18，松手后重建微软雅黑字体图集）、背景不透明度（30%%–100%%，作用于窗口 / 面板 / 弹窗 / 标题栏）、"
            "顶部导航栏样式（胶囊导航 / 经典页签）、重置导航栏布局、地图左右键互换（仅地图内）、地图光标大小（50%%–200%%，默认 100%%，实时预览）、"
            "页面描述模式（保留文字描述 / 精简为悬停提示）、提示框背景不透明度、群系列表高度、界面动画。"
            "设置即时生效并自动保存到 mods/BediEditor/ui.json。"
            "主窗口位置 / 大小、经典页签顺序与独立窗口布局也会随 ui.json 保存：关闭游戏重开后恢复到上次的位置和大小（换分辨率时自动钳制到屏幕可见范围内）；主窗口可拖标题栏移动、拖右下角调整大小。"
        );
        ImGui::TextWrapped(
            "页面描述：默认「精简为悬停提示」——隐藏各页/各设置项旁的大段说明文字，改为鼠标悬停相关控件或 “(?)” 图标时显示提示；"
            "“提示框背景不透明度”只影响悬停提示框（30%%–100%%，默认 96%%），不影响右键菜单/弹窗。切到「保留文字描述」则恢复原内联说明样式。"
        );
        ImGui::TextWrapped(
            "界面动画：可逐项开关——主题/主题色渐变、页面/窗口淡入淡出与分离/合并动画、导航胶囊滑动与页签拖动滑动、地图平滑缩放/跟随、选框流动虚线、「已修改」闪烁提示、界面平滑滚动（列表 / 设置页 / NBT 树）；"
            "总开关关闭时全部动画关闭（各分项状态保留）。"
        );
        ImGui::TextWrapped(
            "关闭淡出：点 X / 按 Esc / 按打开关闭快捷键关闭编辑器时，约 0.20s 淡出（受「页面 / 窗口淡入淡出」开关控制）：窗口控件与独立窗口由样式 alpha 淡出，"
            "地图画布 / 预览等自绘内容由前景窗口背景色遮罩淡出；淡出期间仍视为打开（鼠标保持捕获、游戏输入被屏蔽、界面交互被禁用），结束后才恢复鼠标状态。"
            "淡出中按开关会取消关闭并平滑淡回（不重置地图视图）；Esc 在淡出中忽略；关闭动画关闭时立即关闭（与原行为一致）。"
        );
        ImGui::TextWrapped(
            "界面平滑滚动：设置 / 关于等主窗口内容、群系列表、HSA 读取列表、HSA 扫描结果列表、NBT 树均以 1-exp(-dt*14) 缓动滚动；滚轮落在列表上时只滚动该列表，不会同时滚动主窗口；"
            "按住左键（拖滚动条 / 点条目 / 框选）或文本输入中 / 弹窗打开时让位给原生滚动；关闭「界面平滑滚动」后恢复原生滚动。独立窗口（经典页签拖出）内的页面内容使用原生滚动（页面内的群系 / HSA 列表仍为平滑滚动）。"
        );
        ImGui::TextWrapped(
            "地图光标：设置 → 地图光标可调「选区光标大小」50%%–200%%（默认 100%%、步进 5%%），下方实时预览选区 / 加选 / 减选 / 移动四种光标；"
            "只影响地图画布上的自绘选区光标，不影响默认鼠标光标（由下方「默认鼠标光标」单独控制）、按钮或其他控件。地图上拖动选区时的 1.08× 高亮放大会与设置值相乘，热点始终锚定在鼠标处。"
        );
        ImGui::TextWrapped(
            "默认鼠标光标：设置 → 默认鼠标光标可调箭头 / 文本输入 I 型 / 调整窗口大小光标的大小 50%%–200%%（默认 100%%、步进 5%%），下方实时预览三种光标；"
            "使用 ImGui 软件光标绘制并即时生效，保存到 ui.json 的 defaultCursorScale；不影响地图选区自绘光标。"
        );
        ImGui::TextWrapped(
            "窄窗口自适应：按钮 / 复选框 / 下拉框 / 滑块 / 输入框 / 说明文字在放不下时自动换行（按钮行可跨行排列）；过长的按钮标签已缩短并保留悬停提示；"
            "约 520 px 宽的窗口下主要控件仍可操作，不再被右侧边框遮挡。HSA 区的目标方块输入、快捷添加按钮等已拆成独立行，HSA 区域列表的坐标/类型/删除也会自动换行。"
        );
        ImGui::TextWrapped(
            "顶部导航栏：胶囊导航为圆角轨道 + 主题色胶囊高亮（高亮胶囊会滑动到新位置），保持原行为：点击或按住鼠标左右拖动切换页面，"
            "不支持拖动排序 / 分离窗口。经典页签为原 TabBar 风格（圆角上沿 + 主题色上划线），除点击切换外还支持浏览器式操作："
            "按住页签左右拖动可调整顺序（其他页签滑动让位、插入处显示主题色指示条）；把页签拖到主窗口外松开 → 该页在新窗口打开（淡入放大）；"
            "把新窗口的页签或标题栏拖回主窗口（页签栏内按落点插入，内容区恢复原位置）→ 合并；点独立窗口的 X 或「合并回主窗口」按钮也会合并（窗口收进页签的动画）；"
            "拖动中页签以半透明幽灵跟随光标并提示「新建窗口 / 合并回主窗口」；独立窗口始终显示在主窗口之上（不会被主窗口盖住找不到），点 X / 「合并回主窗口」/ 拖标题栏均可收回。"
"独立窗口里的下拉菜单（如 HSA 新增类型）等弹层始终显示在最前，不会被其他独立窗口盖住，可正常点选。"
            "经典页签模式下拖动主窗口时，页签随窗口整体平移、不再左右晃动/回弹（导航横向动画仅用于页签重排/让位，窗口拖动期间冻结相对动画）。"
            "切到胶囊导航时，所有独立窗口会自动合并回主窗口；胶囊导航按住某项时该项会轻微放大（约 +10%% 宽、上下 +2.4px，带平滑动画，受「导航胶囊滑动 / 页签滑动」开关控制）。"
            "「设置 → 顶部导航栏 → 重置导航栏布局」：恢复原始顺序（地图 方块信息 实体 玩家 结构 区块 群系 设置 关于）、合并所有独立窗口、回到地图页，并清除已保存的页签布局。"
            "页面切换时内容区域淡入（约 0.18s），不会瞬间硬切。"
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
            "鼠标悬停时左下角显示 (x, y, z)、群系（中文名 + 英文 ID：参照 MCWiki「生物群系/ID/基岩版」）、方块名。"
            "工具栏「网格 / 坐标 / 群系着色 / 加载范围」可切换；群系着色用草地染色显示各群系分布，便于检查群系修改结果。"
            "「加载范围」用绿色边界 + 淡绿高亮标出玩家可加载 / 可编辑的区块（服务端已加载，以玩家为中心，范围随玩家位置与模拟/渲染距离设置变化；参考 MCWiki："
            "模拟距离主要控制 tick，渲染距离控制可见/加载范围；以服务端实际已加载为准）；范围外区块被压暗、无法修改群系（不采用内存强制加载/覆写）。"
            "贴图首次加载每帧最多 8 张，新区域会逐帧补齐。"
        );
        ImGui::TextWrapped(
            "鼠标（默认）：左键拖动 = 平移地图；滚轮 = 以鼠标为中心缩放；右键点方块 = 选中（黄框）；"
            "地图选区光标：普通选区=十字准星；加选区（Shift/加选模式等）=右下带 + 的十字；减选区（Alt/减选模式等）=右下带 − 的十字；"
            "移动选区（Ctrl+Shift / Ctrl+Alt 拖选区）=指针+右下虚线选框（矢量绘制，带白色描边，拖动时放大并高亮）。"
            "四种光标大小可在设置 → 地图光标调整（50%%–200%%，默认 100%%）并实时预览。"
            "右键双击 = 快速选中该方块所在整个区块（16×16）；Ctrl+右键单击 = 切换一个多选方块（橙色标记，用于批量加 HSA 刷怪点）；"
            "Ctrl+右键拖动 = 连续多选方块（沿拖动路径添加橙色点，不再加选框；单击已有点可取消）。"
            "需要加选框时用：加选模式 / Shift+右键拖动，或 Ctrl+Shift+右键拖动（未按在选区上）；Ctrl+Alt+右键拖动（未按在选区上）= 减选框。"
            "地图工具栏有「清除选区」与「清除多选（N）」（一键清除全部橙色多选方块；区块页 HSA 区也有「清除多选」）。"
            "「设置 → 地图操作 → 地图内左右键互换」开启后：左键 = 选取/框选/移动选区，右键拖动 = 平移地图（组合键不变；仅地图画布内生效）。"
        );
        ImGui::TextWrapped(
            "选区移动：按住 Ctrl+Shift 或 Ctrl+Alt，在选择键（默认右键）按住选区内部或轮廓拖动 → 整个选区按整格平移，不改变形状（加选/减选构成的多边形、带洞区域会一起移动）；"
            "未按在选区上时 Ctrl+Shift = 加选框、Ctrl+Alt = 减选框（保持原行为）。悬停或按住选区时选区边框会平滑加粗并发光，拖动时有呼吸脉冲与 Δx/Δz 提示（受「选框流动虚线」动画开关控制）。"
        );
        ImGui::TextWrapped(
            "选区（PS 风格矩形选框工具）：工具栏「选区模式」= 新建（替换）/ 加选 / 减选；右键拖动即可框选，"
            "拖动中按住 Shift 临时加选、按住 Alt 临时减选（优先级高于模式按钮）。"
            "选区由若干矩形加 / 减操作按顺序合成：可拼出任意直角多边形、带洞形状（后减的挖掉先加的）；"
            "选中区域以蓝色高亮，并沿真实轮廓（外轮廓 + 洞）画 PS 风格黑白流动虚线，拖动中实时显示合成结果；"
            "蓝色预览 = 新建 / 加选，红色预览 = 减选。"
            "结构导出 / 导入与区块 / HSA 使用选区的紧包围框（实际选中区域的外包框）；群系修改使用精确的加 / 减选区。"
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
        ImGui::PushTextWrapPos(0.0f); // 长条目自动换行，避免被窗口右侧截断
        ImGui::BulletText(
            "「在选中方块加 HSA」：刷新点 = 选中方块上方 Y偏移 格（默认 +1，即方块顶面西北角），"
            "盒子为边长 2×半宽（默认 8 → 16×16×16）的立方体、以刷新点为中心；Y偏移 / 半宽可调。"
        );
        ImGui::BulletText(
            "「重复添加 HSA」：不勾选（默认）时先替换（清空）目标区块原有 HSA 再添加本次 HSA；勾选时保留原有 HSA、直接原地追加，"
            "允许完全相同/重复的盒子叠加（HSA 可在原地叠加，读取列表与 CoralFans 等工具可看到多个）。该开关对「在选中方块加 HSA」"
            "「多选方块批量加 HSA」「整区块批量 HSA」均生效；区块粘贴仍按原规则替换目标 HSA。"
        );
        ImGui::BulletText(
            "「整区块批量 HSA」：X/Z 满区块、刷新点 = 区块中心列地表上方一格、Y 以刷新点为中心 ±半宽；"
            "按「重复添加 HSA」决定替换该区块原有 HSA 还是保留并原地追加（允许重复）。"
        );
        ImGui::BulletText(
            "地图 Ctrl+右键可多选方块（橙色标记，再点同一方块取消），「多选方块批量加 HSA」按当前类型 / 半宽 / Y偏移"
            "一次给多个位置加刷新点（按区块分组；不勾选「重复添加 HSA」时先替换各区块原有 HSA，勾选时保留并原地追加）。"
"下界（dim=1）多选的 Y 取「玩家当前高度向下的可见顶面」（见下方下界说明），不再选到屋顶基岩/天花板或越界高度。"
        );
        ImGui::BulletText(
            "「快捷添加 HSA（目标方块上方）」：在选区每列取与地图同层的可见顶面方块（主世界=高度图地表；下界=从玩家所在层向下第一个可见方块），"
            "若顶面方块 Name == 目标方块，则在其上方 Y偏移 格加刷新点。目标方块可改（输入方块 Name，如 minecraft:gold_block 金块），也可点「恢复默认方块」："
            "下界要塞=下界砖块(minecraft:nether_brick)、女巫小屋=云杉木板(minecraft:spruce_planks)、海底神殿=海晶石(minecraft:prismarine)、"
            "掠夺者前哨站=白桦木板(minecraft:birch_planks)；切换新增类型自动带出对应默认。只修改匹配到目标方块的区块（未匹配区块原有 HSA 不动）；按「重复添加 HSA」替换或原地追加；单次最多 4096 个匹配列。"
        );
        ImGui::BulletText(
            "重复盒子按位置相邻分组写入（同一位置的多个盒子连续排列），读取列表标题显示「含 N 个重复叠加」；CoralFans /hsa list 按盒子顺序逐条输出，"
            "分组后同一位置的叠加上限会连续列出（聊天栏只显示末尾若干条时也更容易看到多个）。"
        );
        ImGui::BulletText(
            "复制 / 粘贴区块默认同时复制 HSA：按区块内相对坐标搬到目标区块、替换目标原有 HSA（可取消「粘贴时同时复制 HSA」）；"
            "旧剪贴板文件无 HSA 信息时不改动目标 HSA；剪贴板文件 .bedichunk 也包含 HSA。"
        );
        ImGui::PopTextWrapPos();
        ImGui::TextWrapped(
            "限制与生效：整区块批量加 HSA、区块复制 / 粘贴、结构导出 / 导入需要对应区块已在服务端加载（约玩家周围 10 区块）；"
            "单点 / 多点加 HSA 只写 DB、不要求区块已加载。HSA 写入后重载区块或重进游戏生效（写入成功后编辑器顶部会显示"
            "「退出重进后生效」提示）；读取结果会注明来源，「扫描附近 HSA」统计 LevelDB 与区块内存两种来源。"
);
        ImGui::TextWrapped(
            "读取列表：读取到的 HSA 放在可滚动列表中显示（像群系列表一样，防止页面过长）；拖动列表下方分隔条调整高度（80–600 px，默认 200 px），"
            "双击恢复默认 200 px，也可在设置页 → 布局 → HSA 列表高度调整；重复叠加的条目会逐个列出，标题显示重复数量，读取结果也会注明「其中 N 个为重复叠加」。"
            "「扫描附近 HSA」的区块列表同样放在可滚动列表中。"
);
ImGui::TextWrapped(
"下界（dim=1）说明：下界高度图常指向屋顶/越界（128 或 126），照高度图只会显示最顶层基岩；固定从屋顶下方（y=111）扫也可能扫到天花板。"
"因此下界地图与整区块 HSA 改为「以玩家当前高度为准」：从玩家脚下方块所在 Y 向下找第一个可见方块（跳过空气/占位子区块/玻璃/屏障/传送门，基岩兜底）。"
"玩家站在哪一层，地图就显示那一层的平台/地形/岩浆海，Ctrl+右键多选的 Y、单点/多选/整区块 HSA 的刷新点也都落在玩家所在层；"
"要改别的层，站到/飞到对应高度再操作即可。下界只有「1 下界要塞」会生成对应刷怪点（2 沼泽小屋 / 3 海底神殿 / 5 掠夺者前哨站属主世界结构）；"
"新增类型下拉在切换到下界时自动默认「1 下界要塞」，选其他类型会红字提示，写入结果也会附注提醒。"
"整区块批量 HSA 的刷新点取区块中心列（8,8）玩家所在层向下最高方块上方一格，盒子以刷新点为中心 ±半宽。"
);
ImGui::TextWrapped(
"选区与多窗口：HSA 的「当前区块」/「读取当前区块 HSA」/整区块批量按最近一次加选框定位（多选框时不再用全部选框的包围框中心，"
"避免读到两个选框之间不属于任何选框的区块）；独立窗口中的下拉菜单等弹层会始终显示在最前，不会被其他独立窗口盖住而点不中。"
        );
    }

    if (ImGui::CollapsingHeader("群系编辑", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "「群系」页：地图右键选方块自动显示当前群系（也可点「重新读取」）；群系列表带中文译名（参照 MCWiki「生物群系/ID/基岩版」，显示为「中文名 + 英文 ID」），"
            "可按中文名 / 英文名 / id 搜索，选中后显示「中文名 (英文)（id）」；框选区域后点「将选区改为目标群系」，把选区内每一列的整列群系（所有 Y）改为目标群系"
            "（与 BedrockMap 的 set biome 一致，洞穴等 3D 群系也会一起改）。"
        );
        ImGui::TextWrapped(
            "可编辑范围：只有服务端已加载的区块（地图「加载范围」绿色范围内）能修改群系；区块随玩家位置加载/卸载，范围与渲染距离/模拟距离设置有关"
            "（基岩版模拟距离主要控制 tick，渲染距离控制可见/加载；以服务端实际已加载为准）；范围外/未加载区块不会生效，也不做内存强制加载或覆写。"
        );
        ImGui::TextWrapped(
            "实现：已加载区块用游戏自己的 LevelChunk::_setBiome 修改内存群系（并回写 2D 群系数组），随后直接写回 LevelDB 的 Data3D / Data2D 并回读校验"
            "（实测 saveLiveChunk 不落盘群系）；DB 里还没有 Data3D 的新生成区块用内存 serializeBiomes() 现场生成完整 Data3D 写入，不再依赖游戏退出保存；"
            "空子区块（0xFF）的非选中列填成原群系（调色板混入 255 会被加载器拒绝，重进后整块群系会回退）；写入后校验选中列表层与顶层（rel 383），"
            "并做 6 次延迟复核防止游戏并发保存把旧群系/空层写回 DB。"
            "新生成 / 尚未被游戏保存的区块（没有区块版本键 44）要先让游戏完整存盘（saveLiveChunk：方块 + Data3D + 版本键 44；落盘后校验 44/43/子区块键存在）再改写 43；"
            "不能只补写 44——那样游戏重进会把该区块当成「已存盘但方块为空」，导致整块方块消失；若游戏存盘失败或区块未加载则安全跳过（不写 44、不动方块），退出重进后再试。"
            "未加载区块：仅当 DB 里已有 Data3D / Data2D（以前加载/保存过）时，勾选「同时修改未加载区块」才会尝试 raw 改写；未保存过数据的新区域不会生效（会跳过并在结果中提示）。"
            "生效：服务器侧（刷怪 / 群系判定）立即生效；客户端地形颜色、雾气等渲染通常要重新加载区块或重进世界才更新。"
            "修改成功后编辑器顶部会显示「退出重进后生效」提示（离开世界自动清空，也可点「已重进/已重载」关闭）。"
            "地图悬停里的群系来自客户端区块数据，若未刷新可「刷新地图」或重进世界。"
        );
    }

    if (ImGui::CollapsingHeader("结构导出 / 导入", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "结构格式为基岩版 .mcstructure（format_version 1，含方块调色板与状态、方块实体、实体、structure_world_origin）；"
            "文件在 mods/BediEditor/structures/。导出范围为选区 X/Z + Y 上下限（上限约 40 万格）；导入按原尺寸放置、逐个写入（含空气→清空），"
            "耗时任务分帧执行并显示进度。导出 / 导入只支持服务端已加载区块（地图「加载范围」绿色范围内；以服务端实际已加载为准）；"
            "导入前建议先用「区块」页签复制一份目标区块做备份。"
        );
    }

    if (ImGui::CollapsingHeader("实体 / 玩家 / NBT 编辑", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "实体列表为附近 64 格内实体（含玩家）；可传送 / 移除（玩家不可传送 / 移除）、编辑实体 / 玩家 NBT（树形编辑或 SNBT 文本）。"
            "玩家 NBT 直接写回服务端玩家实体，修改不当可能掉线 / 异常，改前可先导出备份；保存时游戏会规范化部分字段，回读可能与写入略有差异（正常）。"
            "NBT 树：右键点选 / 按住右键拖动多选，松开弹出菜单（复制 / 剪切 / 删除 / 粘贴 / 替换 / 导出片段 / 导入片段）；"
            "标签旁显示中文注解（参考 Minecraft Wiki《基岩版存档格式》的实体 / 方块实体 / 物品格式：Pos 坐标、Motion 速度、Inventory 物品栏、"
            "abilities 玩家能力、ActiveEffects 状态效果、Attributes 属性、方块实体/物品字段等），悬停注解看详细说明，工具栏「中文注解」可开关；"
            "Byte 标签为数字输入框；「添加子标签…」可加任意类型子标签；片段保存在 mods/BediEditor/snippets/。"
            "建议在每次编辑前先点「重新读取」一次：NBT 可能被游戏或其它操作改动，用旧数据写入会覆盖这些改动；"
            "各 NBT 编辑界面（树形 / SNBT）顶部都有该提示。"
        );
        ImGui::TextWrapped(
            "v1.9.4 新增 / 修复：① 列表长按上下键：魔咒列表与 Name/ID 候选列表在浮层打开时认领 ↑↓/Tab 键，长按可连续切换词条且不再退出编辑 / 移动输入框光标（单击行为不变）；"
            "② 魔咒列表支持鼠标滚轮滚动：浮层打开时滚轮归列表，不再带动弹窗正文 / NBT 树；Name/ID 候选列表同样支持；"
            "③ 魔咒列表与 Name/ID 候选列表加入平滑滚动动画（1-exp(-dt*16)，与其它列表一致；关闭「界面平滑滚动」时直接到位）；"
            "④ 物品栏 / 末影箱弹窗加入打开淡入（约 0.18s）与关闭淡出（约 0.16s），遮罩同步淡入淡出，淡出期间禁止交互；关闭时仍先自动应用未提交修改。"
        );
        ImGui::TextWrapped(
            "v1.9.3 新增 / 修复：① 方块实体 SNBT 编辑接入自动换行（方块信息页「SNBT 文本」与玩家/实体页共用 SnbtEditor；写入时去掉字符串外换行）；"
            "② 搜索改为「拼音首字母 / 全拼 + 重定向」：游戏内无法用输入法输入中文，取消中文名子串搜索；cfk / caofangkuai → 草方块，旧 ID / 旧名重定向 grass→grass_block、tallgrass→short_grass、leaves→oak_leaves、yellow_flower→dandelion、shitou→stone 等，精确 ID 优先（stone → stone）；失焦自动套用候选（输入 cfk 后直接点「添加到槽位」会加入 grass_block）；"
            "③ 1.26.60 方块 ID 表全面更新（1507 条，Wiki Blocks2 + 原版语言）：补齐 grass_block / stone / oak_leaves / short_grass / tall_grass / dandelion / poppy / oak_planks / stone_bricks 等，并加 36 条旧方块别名（grass / tallgrass / leaves / wool / log / planks 等），修复「未知物品 / 缺少中文名」与草方块查不到的问题；"
            "④ 图标按群系染色：资源包把草 / 树叶贴图做成灰度图由游戏染色，图标现在按 TintMethod 取当前群系颜色（草 / 树叶 / 水 / 蕨等）；草方块侧面识别为 grass_side overlay（TGA 半透明草边）并叠到 dirt 底；十字/平面植物（矮草丛、高草丛、花、树苗等）改为平面图标；TGA 解码本身正常（stb 已验证），此前发灰是缺染色 + 草方块 ID 不在旧表；"
            "⑤ 物品栏 / 末影箱：tag 编辑区下沿新增拖拽分隔条（下沿拖动改高度 120–600、双击恢复 260、保存 invTagHeight）；多余文字提示收进悬停说明与 (?) 浮层（tag 标题压缩为一行；空槽位 / 非 Compound 提示改用 (!) 悬停；搜索与数量说明放到 placeholder / 按钮 tooltip）；"
            "⑥ 玩家页 / 实体页 / 方块实体页的「写入 NBT」「重新读取」按钮（树形 + SNBT 共 12 个）改为主题色；"
            "⑦ 编辑魔咒 id 时弹出魔咒列表（参照 Wiki 基岩版魔咒 ID 0–41，含风爆 / 致密 / 破甲 / 突进）：NBT 树中 ench / StoredEnchantments 列表元素内的 id 字段（Short/Int）改为文本输入 + 列表浮层，可按数字 / 拼音首字母 / 全拼 / 标识符筛选（sharp→#9 锋利、bh→保护、loot→#14 抢夺）；上下键选择、Tab/Enter 确认、点击应用、失焦自动套用；写入 Short/Int 并入撤销栈；附魔列表也写进悬停说明。"
        );
        ImGui::TextWrapped(
            "v1.9.2 新增 / 修复：① 实体页性能：ID 归一化与图标尺寸查询改为 O(1) 映射（原 normalizeId 每行线性扫 1739 条并分配字符串），实体列表绘制耗时约 11.6 ms/帧 → 0.05 ms/帧，实体页帧率约 70 → 138 FPS（12 个实体，26.60 实测）；"
            "② SNBT 文本自动按窗口宽度换行（安全位置断行，不拆 token/字符串；写入时去掉字符串外换行，字符串内保留），支持长 NBT 单行内容；"
            "③ 物品栏弹窗尺寸随字号缩放（24 px 字号下不再裁切字段/按钮），tag 编辑区新增可拖拽分隔条（120–600 px，默认 260，双击恢复，保存 ui.json invTagHeight）；"
            "④ 缺 Name / air 的占位条目按空槽位处理：不显示问号/∅、不计入「已用 N 格」，向该槽位添加物品时移除占位条目；空槽位与未知图标不再画「?」；"
            "⑤ Ctrl+双击 ench：不存在时创建并加入 1 条附魔，已存在时向 ench 内追加 1 条（Compound 含 id/lvl 两个 Short，默认 id=0 保护 / lvl=1，不覆盖）；"
            "⑥ 3D 模型方块与缺失物品改用 Minecraft Wiki 渲染图（铁砧 / 砂轮 / 附魔台 / 酿造台 / 铜傀儡像 / 箱子 / 旗帜 / 盾牌 / 木长矛 / 钻石鹦鹉螺盔甲 等，83 条 ID / 69 张 PNG，assets/renders/，CC BY-NC-SA 3.0）；"
            "其余方块等轴测改为 52×60 真等轴测比例（高 60、宽 52）。"
        );
        ImGui::TextWrapped(
            "v1.9.1 新增：实体 / 方块信息显示游戏内头像与中文名（实体优先使用 Wiki Face 头像，未配头像回退全身图；中文名取内置表）；"
            "根标签行（导出片段 / 导入根标签——导入无名称 Compound 时需先填写标签名）；"
            "物品栏 / 末影箱快捷编辑（Inventory / EnderChestInventory 行旁按钮：游戏内物品图标、Slot 值、ID 自动补全、数量、元数据（Damage）、内嵌 tag 树、添加 / 删除 / 应用 / 重置）；"
            "物品 / 实体 / 方块 ID 自动补全（图标 + 中文名，↑↓ 切换、Tab 确认、Enter / 鼠标点击套用）；空槽位不显示占位符号（留空；缺 Name 的占位条目按空槽位处理并排除在已用格数外）。"
        );
        ImGui::TextWrapped(
            "注意：物品栏顶层的 Damage 是「元数据 / 数据值」（如羊毛颜色、药水类型、木头种类），不是耐久损坏值；损坏值在 tag 内的 Damage（Int，0 = 全新）。"
            "编辑 tag 时，提示行里的 display / ench / Unbreakable / Damage 可分别悬停查看说明（悬停词会动画加粗并带下划线），按住 Ctrl 双击左键可快速把对应标签添加到 tag 根（已存在不覆盖，Ctrl+Z 可撤销）；Ctrl+双击 ench 会创建 ench 或向其中追加含 id/lvl（Short）的附魔 Compound；空槽位没有 tag。"
        );
        ImGui::TextWrapped(
            "数值编辑：先鼠标点击数字输入框进入编辑（框内有焦点），再滚轮直接加减数值（Shift 加速：整数 ±10、浮点 ±1、十六进制 ±0x10）；"
            "仅悬停不会改值（避免滚动列表时误改其它数值）；点击其他位置或按 Enter/Esc 退出编辑后恢复普通滚动；"
            "行内 -/+ 按钮支持长按连续加减，按得越久越快（0.35s 后开始连发，间隔 0.11s→0.025s，步长 1→2→3→5→10，浮点按 0.1×步长）；一次长按只记一步撤销。"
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
            "快捷键：默认 M 打开 / 关闭编辑器（可在「设置 → 编辑器快捷键」更改；Esc 固定可关闭）。地图：左键拖动平移、滚轮缩放、右键点选方块、右键双击选整区块、"
            "右键拖动框选（Shift 加选、Alt 减选）、Ctrl+右键拖动加选框（+Alt 减选框）、Ctrl+右键单击多选。"
            "NBT 树：右键点选 / 按住右键拖动多选，松开弹出菜单。"
        );
    }

    if (ImGui::CollapsingHeader("参考与致谢", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped(
            "参考：bedrock-dev/BedrockMap（功能与格式）、bedrock-level（LevelDB / HSA / mcstructure 格式）、"
            "CoralFans-Dev/CoralMap（DX11 / ImGui 接入，CC0）、LeviLamina（加载器）；"
            "NBT 标签中文注解参考 Minecraft Wiki《基岩版存档格式》（实体格式 / 方块实体格式 / 物品格式）。"
            "BediEditor 1.9.4，MIT 许可。"
        );
    }
}

} // namespace bedieditor
