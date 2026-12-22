#include "ui/BlockInspector.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"

#include "diag/Log.h"
#include "ui/MapView.h"
#include "ui/NbtTreeView.h"
#include "world/EditQueue.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <cstdio>
#include <string>

namespace bedieditor {

BlockInspector& BlockInspector::getInstance() {
    static BlockInspector instance;
    return instance;
}

void BlockInspector::draw() {
    auto& w = world();
    if (!w.inWorld) {
        ImGui::TextUnformatted("未在世界中。");
        return;
    }

    MapView::Picked p = MapView::getInstance().picked();
    if (!p.valid) {
        if (hints::inlineDesc()) ImGui::TextWrapped("先在地图右键选方块，或点下面按钮选中准星所指的方块。");
        if (ImGui::Button("选中准星所指的方块")) {
            MapView::getInstance().selectCrosshairBlock();
        }
        hints::tipLast("先在地图右键选方块，或点此按钮选中准星所指的方块。");
        return;
    }

    // ---- 请求方块快照（主线程采集，UI 只读快照，绝不在渲染线程碰游戏数据）----
    static int s_reqX = 0, s_reqY = 0, s_reqZ = 0;
    static bool s_forceRefresh = true;
    if (s_forceRefresh || p.x != s_reqX || p.y != s_reqY || p.z != s_reqZ) {
        s_reqX      = p.x;
        s_reqY      = p.y;
        s_reqZ      = p.z;
        s_forceRefresh = false;
        snap::requestBlock(p.x, p.y, p.z);
    }

    snap::BlockInfo info = snap::block();
    bool fresh = info.valid && info.x == p.x && info.y == p.y && info.z == p.z;
    if (!fresh) {
        ImGui::Text("读取中… (%d, %d, %d)", p.x, p.y, p.z);
        return;
    }

    ImGui::Text("方块: %s", info.blockName.c_str());
    ImGui::Text("坐标: (%d, %d, %d)   区块: (%d, %d)", info.x, info.y, info.z, info.x >> 4, info.z >> 4);
    if (!info.biomeName.empty()) {
        ImGui::Text("生物群系: %s", info.biomeName.c_str());
    }

    ImGui::Separator();

    const bool sp = snap::singlePlayer();

    // ---- 方块替换（单人）----
    if (sp) {
        static std::string s_blockName = info.blockName;
        static char        s_input[128] = {};

        ImGui::TextUnformatted("编辑（单人模式）:");
        if (ImGui::InputText("方块名", s_input, sizeof(s_input), ImGuiInputTextFlags_EnterReturnsTrue)) {
            s_blockName = s_input;
        }
        ImGui::SameLine();
        if (ImGui::Button("设置此方块") && !s_blockName.empty()) {
            edit::Request r;
            r.kind = edit::Request::Kind::SetBlock;
            r.pos  = BlockPos(info.x, info.y, info.z);
            r.dim  = w.dimId;
            r.text = s_blockName;
            edit::submit(std::move(r));
            s_forceRefresh = true;
        }
        std::string result = edit::lastResult();
        if (!result.empty()) {
            ImGui::SameLine();
            ImGui::TextUnformatted(result.c_str());
        }
        ImGui::Separator();
    } else {
        ImGui::TextUnformatted("编辑仅限单人世界（多人联机编辑在后续版本）。");
        ImGui::Separator();
    }

    // ---- 方块实体 NBT（树形编辑 / SNBT 文本），数据来自快照 ----
    static uint64_t    s_lastGen   = 0;
    static int         s_frame     = 0;
    static int         s_reloadAt  = -1;
    static char        s_rawBuf[65536] = {};
    static NbtTreeView s_tree;

    ++s_frame;

    // 新的快照 generation → 刷新编辑器内容（写入后 delayed 刷新也走这里）
    if (info.generation != s_lastGen) {
        s_lastGen = info.generation;
        if (info.hasBlockEntity) {
            bool ok = s_tree.loadFromSnbt(info.nbt);
            std::snprintf(s_rawBuf, sizeof(s_rawBuf), "%s", info.nbt.c_str());
            diag::log("BlockInspector: load snapshot gen=%llu be=1 len=%zu treeOk=%d", (unsigned long long)info.generation, info.nbt.size(), ok ? 1 : 0);
        } else {
            s_tree.clear();
            s_rawBuf[0] = 0;
        }
    }

    // 写入后延迟刷新
    if (s_reloadAt >= 0 && s_frame >= s_reloadAt) {
        s_reloadAt = -1;
        snap::requestBlock(info.x, info.y, info.z);
    }

    if (!info.hasBlockEntity) {
        ImGui::TextUnformatted("方块实体: 无");
        return;
    }

    if (sp) {
        if (ImGui::BeginTabBar("nbtEditMode")) {
            if (ImGui::BeginTabItem("树形编辑")) {
                if (ImGui::Button("写入 NBT##tree")) {
                    if (s_tree.loaded()) {
                        edit::Request r;
                        r.kind = edit::Request::Kind::LoadNbt;
                        r.pos  = BlockPos(info.x, info.y, info.z);
                        r.dim  = w.dimId;
                        r.text = s_tree.toSnbt();
                        diag::log("BlockInspector: write BE NBT @(%d,%d,%d) len=%zu", info.x, info.y, info.z, r.text.size());
                        edit::submit(std::move(r));
                        s_tree.clearDirty();
                        s_reloadAt = s_frame + 30;
                    } else {
                        diag::log("BlockInspector: write skipped, tree not loaded");
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("重新读取##tree")) {
                    snap::requestBlock(info.x, info.y, info.z);
                }
                hints::tipLast("重新读取：重新采集该方块实体的最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
                std::string result = edit::lastResult();
                if (!result.empty()) {
                    ImGui::SameLine();
                    ImGui::TextUnformatted(result.c_str());
                }
                if (!s_tree.loaded()) {
                    ImGui::TextColored(UiTheme::getInstance().errText(), "树形解析失败：请切换到「SNBT 文本」页签查看原始数据。");
                }
                s_tree.draw();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("SNBT 文本")) {
                ImGui::TextUnformatted("高级：直接编辑 SNBT 文本（改完点写入）:");
                if (hints::inlineDesc()) {
                    ImGui::TextColored(UiTheme::getInstance().warnText(), "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改。");
                } else {
                    ImGui::SameLine();
                    hints::hintIcon("提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改。", "##beRawHint");
                }
                ImGui::InputTextMultiline("##beNbtRaw", s_rawBuf, sizeof(s_rawBuf), ImVec2(-1, 220.0f));
                if (ImGui::Button("写入 NBT##raw")) {
                    edit::Request r;
                    r.kind = edit::Request::Kind::LoadNbt;
                    r.pos  = BlockPos(info.x, info.y, info.z);
                    r.dim  = w.dimId;
                    r.text = s_rawBuf;
                    edit::submit(std::move(r));
                    s_reloadAt = s_frame + 30;
                }
                ImGui::SameLine();
                if (ImGui::Button("重新读取##raw")) {
                    snap::requestBlock(info.x, info.y, info.z);
                }
                hints::tipLast("重新读取：重新采集该方块实体的最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
                std::string result = edit::lastResult();
                if (!result.empty()) {
                    ImGui::SameLine();
                    ImGui::TextUnformatted(result.c_str());
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    } else {
        ImGui::TextUnformatted("方块实体 NBT（只读）:");
        ImGui::BeginChild("beNbt", ImVec2(0, 0), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", s_rawBuf);
        ImGui::EndChild();
    }
}

} // namespace bedieditor
