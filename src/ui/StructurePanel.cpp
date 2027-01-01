#include "ui/StructurePanel.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"

#include "ui/MapView.h"
#include "ui/UiLayout.h"
#include "world/ChunkOps.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace bedieditor {

namespace {
} // namespace

StructurePanel& StructurePanel::getInstance() {
    static StructurePanel instance;
    return instance;
}

void StructurePanel::draw() {
    auto& w = world();
    if (!w.inWorld) {
        ui::Text("未在世界中。");
        return;
    }

    MapView&          map = MapView::getInstance();
    MapView::Selection sel = map.selection();
    MapView::Picked    pk  = map.picked();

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
    static int  s_y1 = -64;
    static int  s_y2 = 319;
    static char s_name[128] = {};

    if (hints::inlineDesc()) {
        ui::Text("选区（在「地图」页签右键拖动框选；或用「准星方块」定位）：");
    } else {
        ImGui::TextUnformatted("选区：");
        ImGui::SameLine();
        hints::hintIcon("在「地图」页签右键拖动框选；或用「准星方块」定位（选中的方块会作为 1×1 列）。", "##structSelHint");
    }
    if (sel.valid) {
        ui::Text(
            "  X: %d .. %d   Z: %d .. %d   （%d × %d 格）",
            sel.x1,
            sel.x2,
            sel.z1,
            sel.z2,
            sel.x2 - sel.x1 + 1,
            sel.z2 - sel.z1 + 1
        );
    } else if (pk.valid) {
        ui::Text("  未框选（当前选中方块 %d, %d, %d，将以它为中心的 1×1 列）", pk.x, pk.y, pk.z);
    } else {
        ui::TextColored(UiTheme::getInstance().errText(), "  没有选区：请先在地图框选，或点下面按钮用准星方块定位。");
    }
    if (ui::Button("用准星方块作为选区")) {
        map.selectCrosshairBlock();
    }
    hints::tipLast("把准星当前所指的方块作为选区（1×1 列），并让地图居中到该方块。");

    ImGui::SetNextItemWidth(120.0f);
    ui::InputInt("Y 下限", &s_y1);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ui::InputInt("Y 上限", &s_y2);
    ImGui::SameLine();
    if (ui::Button("全高 (-64~319)")) {
        s_y1 = -64;
        s_y2 = 319;
    }
    hints::tipLast("把 Y 下限 / Y 上限设为全高（-64 ~ 319）");

    int bx1 = 0, bz1 = 0, bx2 = 0, bz2 = 0;
    bool haveBox = false;
    if (sel.valid) {
        bx1 = sel.x1;
        bz1 = sel.z1;
        bx2 = sel.x2;
        bz2 = sel.z2;
        haveBox = true;
    } else if (pk.valid) {
        bx1 = bx2 = pk.x;
        bz1 = bz2 = pk.z;
        haveBox = true;
    }
    if (haveBox) {
        long long vol = static_cast<long long>(bx2 - bx1 + 1) * (bz2 - bz1 + 1) * (std::abs(s_y2 - s_y1) + 1);
        ui::TextDisabled("体积：%lld 格（上限 400000）", vol);
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("结构名");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(260.0f);
    ui::InputTextWithHint("##structName", "留空自动命名 struct_时间", s_name, sizeof(s_name));
    hints::tipLast("结构名（留空自动命名 struct_时间）；导出为 .mcstructure 文件并保存到 mods/BediEditor/structures/。");
    ImGui::SameLine();
    if (ui::Button("导出 .mcstructure")) {
        if (!haveBox) {
            ImGui::OpenPopup("##structMsg");
        } else {
            ops::requestStructureExport(bx1, s_y1, bz1, bx2, s_y2, bz2, s_name);
            std::string msg = "已提交导出作业（结构保存到 mods/BediEditor/structures/）";
            ImGui::OpenPopup("##structMsg");
        }
    }
    hints::tipLast("将当前选区导出为 .mcstructure 结构文件（保存到 mods/BediEditor/structures/；需对应区块已在服务端加载）");
    if (ImGui::BeginPopup("##structMsg")) {
        ImGui::PushTextWrapPos(360.0f);
        ImGui::TextUnformatted(haveBox ? "已提交导出作业，进度见上方。\n文件位于 mods/BediEditor/structures/ 。" : "没有选区，无法导出。");
        ImGui::PopTextWrapPos();
        if (ui::Button("确定")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::Separator();
    ui::Text("导入 .mcstructure（文件位于 mods/BediEditor/structures/）：");

    static int s_selStruct = -1;
    std::vector<std::string> files = ops::listStructures();
    if (files.empty()) {
        ui::TextDisabled("  structures 目录下没有 .mcstructure 文件（先导出一个，或把结构文件复制进去）。");
    } else {
        if (s_selStruct >= static_cast<int>(files.size())) s_selStruct = static_cast<int>(files.size()) - 1;
        if (s_selStruct < 0) s_selStruct = 0;
        std::vector<char const*> items;
        items.reserve(files.size());
        for (auto const& f : files) items.push_back(f.c_str());
        // 列表宽度自适应：宽窗口 420 px，窄窗口不超出内容区（避免被右侧边框裁掉）
        ImGui::SetNextItemWidth(std::min(420.0f, std::max(120.0f, ImGui::GetContentRegionAvail().x)));
        ImGui::ListBox("##structList", &s_selStruct, items.data(), static_cast<int>(items.size()), std::min<int>(static_cast<int>(items.size()), 6));
    }

    static bool s_entities = true;
    ui::Checkbox("导入时生成实体", &s_entities);

    static int s_target = 0;
    ImGui::RadioButton("落点 = 选区最小角", &s_target, 0);
    hints::tipLast("落点 = 选区最小角：X/Z 用选区最小角，Y 用上面的「Y 下限」");
    ImGui::SameLine();
    {
        float const radioW = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ui::visibleTextWidth("落点 = 玩家位置");
        ui::wrapIfNeeded(radioW);
    }
    ImGui::RadioButton("落点 = 玩家位置", &s_target, 1);
    hints::tipLast("落点 = 玩家当前位置（取整）；导入按原尺寸逐个写入（含空气→清空），需目标区块已加载。");
    if (hints::inlineDesc()) {
        ui::TextDisabled("落点：选区最小角 = X/Z 用选区最小角、Y 用上面的「Y 下限」；玩家位置 = 玩家当前位置（取整）。");
    }

    if (ui::Button("导入所选结构") && !files.empty() && s_selStruct >= 0 && s_selStruct < static_cast<int>(files.size())) {
        int ox = 0, oy = 0, oz = 0;
        bool ok = true;
        if (s_target == 0) {
            if (!haveBox) {
                ok = false;
            } else {
                ox = bx1;
                oy = s_y1;
                oz = bz1;
            }
        } else {
            ox = static_cast<int>(std::floor(w.playerX));
            oy = static_cast<int>(std::floor(w.playerY));
            oz = static_cast<int>(std::floor(w.playerZ));
        }
        if (ok) {
            ops::requestStructureImport(files[s_selStruct], ox, oy, oz, s_entities);
        } else {
            ImGui::OpenPopup("##importWarn");
        }
    }
    hints::tipLast("导入所选 .mcstructure：按所选落点、原尺寸逐个写入（含空气→清空），耗时任务分帧执行并显示进度；需目标区块已在服务端加载。");
    if (ImGui::BeginPopup("##importWarn")) {
        ImGui::PushTextWrapPos(360.0f);
        ImGui::TextUnformatted("落点选「选区最小角」时需要先有选区。");
        ImGui::PopTextWrapPos();
        if (ui::Button("确定")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::Separator();
    if (hints::inlineDesc()) ui::TextDisabled("结构格式与导出/导入限制详见「关于」页。");
}

} // namespace bedieditor
