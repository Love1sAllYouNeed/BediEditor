#include "ui/BiomePanel.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"

#include "ui/MapView.h"
#include "ui/SmoothScroll.h"
#include "ui/UiLayout.h"
#include "world/ChunkOps.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

namespace bedieditor {

namespace {

std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
} // namespace

BiomePanel& BiomePanel::getInstance() {
    static BiomePanel instance;
    return instance;
}

void BiomePanel::draw() {
    auto& w = world();
    if (!w.inWorld) {
        ui::Text("未在世界中。");
        return;
    }
    if (!snap::singlePlayer()) {
        ui::Text("群系编辑仅支持单人世界（联机暂不支持）。");
        return;
    }

    MapView&               map  = MapView::getInstance();
    MapView::Selection     sel  = map.selection();
    MapView::Picked        pk   = map.picked();
    std::vector<SelOp>     ops  = map.selectionOps();

    // ---- 作业状态 ----
    ops::Status st = ops::status();
    if (st.running) {
        ui::Text("正在执行：%s", st.label.c_str());
        ImGui::ProgressBar(st.progress, ImVec2(-1.0f, 0.0f));
    } else if (!st.message.empty()) {
        // 长结果自动换行，避免被窗口右边缘截断（读取 HSA / 群系 / 结构等长文案）
        ImVec4 const col = st.error ? UiTheme::getInstance().errText() : UiTheme::getInstance().okText();
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(st.message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    ImGui::Separator();

    // ---- 选区 ----
    int const blocks = map.selectionBlocks();
    if (sel.valid) {
        int addN = 0, subN = 0;
        for (auto const& op : ops) {
            if (op.add) ++addN;
            else ++subN;
        }
        if (blocks >= 0) {
            ui::Text(
                "选区：%d 列（加选 %d 块 / 减选 %d 块）   X %d..%d  Z %d..%d",
                blocks,
                addN,
                subN,
                sel.x1,
                sel.x2,
                sel.z1,
                sel.z2
            );
        } else {
            ui::Text(
                "选区：区域较大   X %d..%d  Z %d..%d（加选 %d / 减选 %d）",
                sel.x1,
                sel.x2,
                sel.z1,
                sel.z2,
                addN,
                subN
            );
        }
        hints::tipLast("将把选区内每一列的整列群系（所有 Y）改为下方所选群系。");
        if (hints::inlineDesc()) ui::TextDisabled("将把选区内每一列的整列群系（所有 Y）改为下方所选群系。");
    } else {
        if (hints::inlineDesc()) {
            ui::TextColored(UiTheme::getInstance().errText(), "选区：无（右键拖动框选；Shift 加选 / Alt 减选；工具栏可切「新建/加选/减选」）");
        } else {
            ui::TextColored(UiTheme::getInstance().errText(), "选区：无");
            hints::tipLast("右键拖动框选；Shift 加选 / Alt 减选；工具栏可切「新建/加选/减选」");
        }
    }

    // ---- 当前群系（自动探测选中的方块）----
    static int  s_lastX = 0, s_lastY = 0, s_lastZ = 0, s_lastDim = -1;
    static bool s_probed = false;
    if (pk.valid && (!s_probed || pk.x != s_lastX || pk.y != s_lastY || pk.z != s_lastZ || w.dimId != s_lastDim)) {
        s_lastX   = pk.x;
        s_lastY   = pk.y;
        s_lastZ   = pk.z;
        s_lastDim = w.dimId;
        s_probed  = true;
        ops::requestBiomeProbe(pk.x, pk.y, pk.z, w.dimId);
    }
    ops::BiomeProbe pr = ops::biomeProbe();
    if (pk.valid) {
        bool sameRow = false;
        if (pr.valid && pr.x == pk.x && pr.y == pk.y && pr.z == pk.z) {
            std::string const prDisp = ops::biomeDisplayName(pr.name);
            char msg[256];
            std::snprintf(msg, sizeof(msg), "选中方块 (%d, %d, %d) 当前群系： %s（id %d）", pr.x, pr.y, pr.z, prDisp.c_str(), pr.biomeId);
            float const availW = ImGui::GetContentRegionAvail().x;
            float const msgW   = ImGui::CalcTextSize(msg).x;
            float const btnW   = ui::buttonWidthOf("重新读取");
            sameRow            = msgW + btnW + ImGui::GetStyle().ItemSpacing.x <= availW;
            ui::Text("%s", msg);
        } else {
            ui::TextDisabled("正在读取群系…");
            sameRow = true;
        }
        // 文本可能因长群系名换行：只有同一行放得下时才把「重新读取」跟在后面
        if (sameRow) ImGui::SameLine();
        if (ui::SmallButton("重新读取")) ops::requestBiomeProbe(pk.x, pk.y, pk.z, w.dimId);
        hints::tipLast("重新读取该方块当前群系（选中的方块变化时会自动读取）");
    } else {
        if (hints::inlineDesc()) {
            ui::TextDisabled("（先在地图右键点一个方块，可查看当前群系）");
        } else {
            ui::TextDisabled("当前群系：—");
            hints::tipLast("先在地图右键点一个方块，即可查看该方块当前群系。");
        }
    }

    ImGui::Separator();

    // ---- 群系列表 ----
    std::vector<ops::BiomeInfo> const list = ops::biomeList();
    static char s_search[64] = "";
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("搜索群系");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220.0f);
    ui::InputText("##biomeSearch", s_search, sizeof(s_search));
    hints::tipLast("按中文名 / 英文名 / id 过滤；列表高度可拖动列表下方分隔条调整");
    if (hints::inlineDesc()) {
        ui::TextDisabled("（共 %zu 个；按中文名 / 英文名 / id 过滤）", list.size());
    } else {
        ImGui::SameLine();
        ui::wrapIfNeeded(ImGui::CalcTextSize("(?)").x + 4.0f);
        std::string const searchHint = "按中文名 / 英文名 / id 过滤；共 " + std::to_string(list.size())
                                     + " 个群系（中文译名参照 MCWiki「生物群系/ID/基岩版」）。\n列表高度：拖动列表下方分隔条调整（也可在设置页 → 布局 → 群系列表高度）。";
        hints::hintIcon(searchHint.c_str(), "##biomeSearchHint");
    }

    static int s_selectedId = -1;
    std::string const query = toLower(std::string(s_search));
    UiTheme& theme = UiTheme::getInstance();
    float    listH = std::clamp(theme.settings().biomeListHeight, UiTheme::kMinBiomeListHeight, UiTheme::kMaxBiomeListHeight);

    // 平滑滚动（与 NbtTreeView 相同的缓动模式）：群系列表子窗口；SetNextWindowScroll 在 BeginChild 前指定本帧位置
    static smooth::ScrollState s_listScroll;
    s_listScroll.preBegin(ImGui::GetIO().MouseWheel, smooth::wheelBlocked());
    ImGui::BeginChild("##biomeList", ImVec2(-1.0f, listH), true);
    s_listScroll.postBegin();

    int shown = 0;
    for (auto const& b : list) {
        std::string const low   = toLower(b.name);
        std::string const idStr = std::to_string(b.id);
        if (!query.empty() && low.find(query) == std::string::npos && b.zh.find(query) == std::string::npos
            && idStr.find(query) == std::string::npos) {
            continue;
        }
        ++shown;
        ImGui::PushID(b.id);
        ImVec4 const col(
            static_cast<float>(b.color & 0xFF) / 255.0f,
            static_cast<float>((b.color >> 8) & 0xFF) / 255.0f,
            static_cast<float>((b.color >> 16) & 0xFF) / 255.0f,
            1.0f
        );
        ui::ColorButton(
            "##c",
            col,
            ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoPicker,
            ImVec2(16.0f, 16.0f)
        );
        ImGui::SameLine();
        char label[200];
        if (!b.zh.empty()) {
            std::snprintf(label, sizeof(label), "%3d  %s  %s", b.id, b.zh.c_str(), b.name.c_str());
        } else {
            std::snprintf(label, sizeof(label), "%3d  %s", b.id, b.name.c_str());
        }
        if (ImGui::Selectable(label, b.id == s_selectedId)) s_selectedId = b.id;
        if (ImGui::IsItemHovered()) {
            hints::tooltip("中文译名参考 MCWiki「生物群系/ID/基岩版」；目标群系以英文 ID 与游戏内群系对应。");
        }
        ImGui::PopID();
    }
    if (list.empty()) {
        ui::TextDisabled("群系列表尚未加载（进入世界后会自动读取）…");
    } else if (shown == 0) {
        ui::TextDisabled("没有匹配的群系");
    }
    s_listScroll.postContent(
        ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup),
        ImGui::GetScrollMaxY()
    );
    ImGui::EndChild();

    // ---- 群系列表高度拖拽分隔条 ----
    {
        ImVec2 const p0 = ImGui::GetCursorScreenPos();
        float const  w  = ImGui::GetContentRegionAvail().x;
        ImGui::InvisibleButton("##biomeListSplitter", ImVec2(w, 9.0f));
        bool const hovered = ImGui::IsItemHovered();
        bool const active  = ImGui::IsItemActive();
        if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            theme.settings().biomeListHeight = 180.0f; // 双击恢复默认高度
            theme.commit();
        } else if (active) {
            float const ny = std::clamp(listH + ImGui::GetIO().MouseDelta.y, UiTheme::kMinBiomeListHeight, UiTheme::kMaxBiomeListHeight);
            if (ny != theme.settings().biomeListHeight) theme.settings().biomeListHeight = ny;
        }
        // 把手：三条短横线（悬停/拖动时主题色）
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float const cx = p0.x + w * 0.5f;
        ImVec4 const grip = (hovered || active) ? theme.accent() : ImGui::GetStyleColorVec4(ImGuiCol_Separator);
        ImU32 const  gc   = ImGui::GetColorU32(grip);
        for (int i = -1; i <= 1; ++i) {
            float const gx = cx + static_cast<float>(i) * 7.0f;
            dl->AddRectFilled(ImVec2(gx - 2.0f, p0.y + 3.5f), ImVec2(gx + 2.0f, p0.y + 5.2f), gc, 1.0f);
        }
        if (hovered && !active) hints::tooltip("拖动调整群系列表高度；双击恢复默认 180 px（也可在设置页 → 布局 → 群系列表高度调整）");
        static bool s_listDragWasActive = false;
        if (s_listDragWasActive && !active) theme.commit(); // 松手后保存
        s_listDragWasActive = active;
    }

    std::string targetName = "（未选择）";
    if (s_selectedId >= 0) targetName = ops::biomeDisplayName(ops::biomeName(s_selectedId));
    ui::Text("目标群系： %s（id %d）", targetName.c_str(), s_selectedId);

    static bool s_includeUnloaded = false;
    ui::Checkbox("同时修改未加载区块", &s_includeUnloaded);
    hints::tipLast(
        "（仅已保存过群系数据的区块；新区域无效）玩家未加载的区块（地图「加载范围」绿色范围外）无法可靠修改：没有存档数据的新区域直接写 DB 不会生效，也不会采用内存强制加载/覆写；"
        "不勾选时未加载区块直接跳过。仅当未加载区块在 DB 里已有群系数据（以前加载/保存过）时，勾选后才尝试 raw 改写。\n"
        "请优先在地图「加载范围」内选择可加载区块。"
    );
    if (hints::inlineDesc()) {
        ui::TextDisabled("仅已保存过群系数据的未加载区块会尝试修改（新区域无效）；未加载区块不会生效（地图「加载范围」外）；只有服务端已加载区块（绿色范围内）可修改。");
    }

    bool const canApplyQt = sel.valid && s_selectedId >= 0 && !st.running;
    if (!canApplyQt) ImGui::BeginDisabled();
    if (ui::Button("将选区改为目标群系")) {
        ops::requestBiomeFill(ops, s_selectedId, w.dimId, s_includeUnloaded);
    }
    if (!canApplyQt) ImGui::EndDisabled();
    hints::tipLast(
        "将选区每一列的整列群系（所有 Y）改为目标群系；仅地图「加载范围」内（服务端已加载）的区块会立即写回并生效，"
        "范围外/未保存过数据的区块不会生效；退出重进（或重新加载区块）后地形颜色等更新。"
    );
    if (hints::inlineDesc()) {
        ui::TextDisabled("（整列所有 Y；仅已加载区块生效；重新加载区块 / 重进世界后生效）");
    }

    ImGui::Separator();
    if (hints::inlineDesc()) ui::TextDisabled("群系编辑机制与限制详见「关于」页。");
}

} // namespace bedieditor
