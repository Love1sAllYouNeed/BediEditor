#include "ui/BiomePanel.h"
#include "ui/UiTheme.h"

#include "ui/MapView.h"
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
        ImGui::TextUnformatted("未在世界中。");
        return;
    }
    if (!snap::singlePlayer()) {
        ImGui::TextUnformatted("群系编辑仅支持单人世界（联机暂不支持）。");
        return;
    }

    MapView&               map  = MapView::getInstance();
    MapView::Selection     sel  = map.selection();
    MapView::Picked        pk   = map.picked();
    std::vector<SelOp>     ops  = map.selectionOps();

    // ---- 作业状态 ----
    ops::Status st = ops::status();
    if (st.running) {
        ImGui::Text("正在执行：%s", st.label.c_str());
        ImGui::ProgressBar(st.progress, ImVec2(-1.0f, 0.0f));
    } else if (!st.message.empty()) {
        ImGui::TextColored(st.error ? UiTheme::getInstance().errText() : UiTheme::getInstance().okText(), "%s", st.message.c_str());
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
            ImGui::Text(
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
            ImGui::Text(
                "选区：区域较大   X %d..%d  Z %d..%d（加选 %d / 减选 %d）",
                sel.x1,
                sel.x2,
                sel.z1,
                sel.z2,
                addN,
                subN
            );
        }
        ImGui::TextDisabled("将把选区内每一列的整列群系（所有 Y）改为下方所选群系。");
    } else {
        ImGui::TextColored(UiTheme::getInstance().errText(), "选区：无（右键拖动框选；Shift 加选 / Alt 减选；工具栏可切「新建/加选/减选」）");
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
        if (pr.valid && pr.x == pk.x && pr.y == pk.y && pr.z == pk.z) {
            ImGui::Text(
                "选中方块 (%d, %d, %d) 当前群系： %s（id %d）",
                pr.x,
                pr.y,
                pr.z,
                pr.name.c_str(),
                pr.biomeId
            );
        } else {
            ImGui::TextDisabled("选中方块 (%d, %d, %d)：正在读取群系…", pk.x, pk.y, pk.z);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("重新读取")) ops::requestBiomeProbe(pk.x, pk.y, pk.z, w.dimId);
    } else {
        ImGui::TextDisabled("（先在地图右键点一个方块，可查看当前群系）");
    }

    ImGui::Separator();

    // ---- 群系列表 ----
    std::vector<ops::BiomeInfo> const list = ops::biomeList();
    static char s_search[64] = "";
    ImGui::SetNextItemWidth(220.0f);
    ImGui::InputText("搜索群系", s_search, sizeof(s_search));
    ImGui::SameLine();
    ImGui::TextDisabled("（共 %zu 个；按名称或 id 过滤）", list.size());

    static int s_selectedId = -1;
    std::string const query = toLower(std::string(s_search));
    ImGui::BeginChild("##biomeList", ImVec2(-1.0f, 180.0f), true);
    int shown = 0;
    for (auto const& b : list) {
        std::string const low   = toLower(b.name);
        std::string const idStr = std::to_string(b.id);
        if (!query.empty() && low.find(query) == std::string::npos && idStr.find(query) == std::string::npos) continue;
        ++shown;
        ImGui::PushID(b.id);
        ImVec4 const col(
            static_cast<float>(b.color & 0xFF) / 255.0f,
            static_cast<float>((b.color >> 8) & 0xFF) / 255.0f,
            static_cast<float>((b.color >> 16) & 0xFF) / 255.0f,
            1.0f
        );
        ImGui::ColorButton(
            "##c",
            col,
            ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoPicker,
            ImVec2(16.0f, 16.0f)
        );
        ImGui::SameLine();
        char label[160];
        std::snprintf(label, sizeof(label), "%3d  %s", b.id, b.name.c_str());
        if (ImGui::Selectable(label, b.id == s_selectedId)) s_selectedId = b.id;
        ImGui::PopID();
    }
    if (list.empty()) {
        ImGui::TextDisabled("群系列表尚未加载（进入世界后会自动读取）…");
    } else if (shown == 0) {
        ImGui::TextDisabled("没有匹配的群系");
    }
    ImGui::EndChild();

    std::string targetName = "（未选择）";
    if (s_selectedId >= 0) targetName = ops::biomeName(s_selectedId);
    ImGui::Text("目标群系： %s（id %d）", targetName.c_str(), s_selectedId);

    static bool s_includeUnloaded = true;
    ImGui::Checkbox("同时修改未加载区块（直接改写 LevelDB 的 Data3D / Data2D）", &s_includeUnloaded);
    ImGui::SameLine();
    ImGui::TextDisabled("（已加载区块：改内存 + 存盘）");

    bool const canApplyQt = sel.valid && s_selectedId >= 0 && !st.running;
    if (!canApplyQt) ImGui::BeginDisabled();
    if (ImGui::Button("将选区群系改为目标群系")) {
        ops::requestBiomeFill(ops, s_selectedId, w.dimId, s_includeUnloaded);
    }
    if (!canApplyQt) ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("（整列所有 Y；重新加载区块 / 重进世界后生效）");

    ImGui::Separator();
    ImGui::TextDisabled("群系编辑机制与限制详见「关于」页。");
}

} // namespace bedieditor
