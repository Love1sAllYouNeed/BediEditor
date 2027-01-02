#include "ui/BlockInspector.h"
#include "ui/GameAssets.h"
#include "ui/UiHints.h"
#include "ui/UiLayout.h"
#include "ui/UiTheme.h"

#include "diag/Log.h"
#include "ui/MapView.h"
#include "ui/NbtTreeView.h"
#include "ui/SnbtEditor.h"
#include "world/EditQueue.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <cstdio>
#include <string>

namespace bedieditor {

namespace {

constexpr float kBlockHeaderIconSize    = 72.0f; // 顶部方块预览
constexpr float kBlockEntityPreviewSize = 64.0f; // 方块实体编辑区的预览

// 图标槽：圆角深色底（与 GameAssets::iconWidget 同色）+ 图标（tex==0 时 GameAssets 自绘“?”占位）+ 细边
constexpr ImU32 kIconSlotBg = IM_COL32(18, 20, 26, 150);

void drawIconSlot(ImDrawList* dl, ImTextureID tex, ImVec2 pMin, float size, float rounding) {
    if (!dl) return;
    ImVec2 const pMax(pMin.x + size, pMin.y + size);
    assets::drawIcon(dl, tex, pMin, pMax, rounding, kIconSlotBg, true);
    dl->AddRect(pMin, pMax, ImGui::GetColorU32(ImGuiCol_Border), rounding, 0, 1.0f);
}

// 文字组行数较少/字号较小时，把光标推到图标下方，避免后续控件压住图标
void finishIconTextRow(ImVec2 const& iconPos, float iconSize) {
    float const  minY = iconPos.y + iconSize + ImGui::GetStyle().ItemSpacing.y;
    ImVec2 const cur  = ImGui::GetCursorScreenPos();
    if (cur.y < minY) {
        ImGui::SetCursorScreenPos(ImVec2(cur.x, minY));
    }
}

} // namespace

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
        if (hints::inlineDesc()) ui::Text("先在地图右键选方块，或点下面按钮选中准星所指的方块。");
        if (ui::Button("选中准星所指的方块")) {
            MapView::getInstance().selectCrosshairBlock();
        }
        hints::tipLast("先在地图右键选方块，或点此按钮选中准星所指的方块。");
        return;
    }

    // ---- 请求方块快照（主线程采集，UI 只读快照，绝不在渲染线程碰游戏数据）----
    static int  s_reqX = 0, s_reqY = 0, s_reqZ = 0;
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
        ui::Text("读取中… (%d, %d, %d)", p.x, p.y, p.z);
        return;
    }

    // 中文名（缺失时回退为 ID）；ID 始终原样显示；预览图每帧调用（GameAssets 内部懒加载/缓存）
    std::string const blockId   = info.blockName.empty() ? std::string("?") : info.blockName;
    std::string       zh        = assets::blockZh(info.blockName);
    if (zh.empty()) zh = "未知方块";
    ImTextureID const previewTex = assets::blockIcon(info.blockName);

    // ---- 标题：方块预览图 + 中文名 + ID + 坐标 / 区块 / 群系 ----
    ImVec2 const headerPos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(kBlockHeaderIconSize, kBlockHeaderIconSize));
    drawIconSlot(ImGui::GetWindowDrawList(), previewTex, headerPos, kBlockHeaderIconSize, 8.0f);
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::BeginGroup();
    ui::Text("%s", zh.c_str());
    ui::TextDisabled("ID: %s", blockId.c_str());
    ui::Text("坐标: (%d, %d, %d)   区块: (%d, %d)", info.x, info.y, info.z, info.x >> 4, info.z >> 4);
    if (!info.biomeName.empty()) {
        ui::Text("生物群系: %s", info.biomeName.c_str());
    }
    ImGui::EndGroup();
    finishIconTextRow(headerPos, kBlockHeaderIconSize);

    ImGui::Separator();

    const bool sp = snap::singlePlayer();

    // ---- 方块替换（单人）----
    if (sp) {
        // 输入框：选中方块变化时自动填入当前方块 ID（方便直接改名）；回车或按钮均触发设置
        static char s_input[128] = {};
        static int  s_inputX = 0, s_inputY = 0, s_inputZ = 0;
        static bool s_inputReady = false;
        if (!s_inputReady || s_inputX != info.x || s_inputY != info.y || s_inputZ != info.z) {
            s_inputReady = true;
            s_inputX     = info.x;
            s_inputY     = info.y;
            s_inputZ     = info.z;
            std::snprintf(s_input, sizeof(s_input), "%s", info.blockName.c_str());
        }

        ui::Text("编辑（单人模式）:");
        bool applyNow = ui::InputTextWithHint(
            "方块名",
            "方块 ID，如 minecraft:stone",
            s_input,
            sizeof(s_input),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll
        );
        ImGui::SameLine();
        if (ui::Button("设置此方块")) applyNow = true;
        std::string const target        = assets::normalizeId(s_input);
        std::string const current       = assets::normalizeId(info.blockName);
        bool              sameAsCurrent = false;
        if (applyNow && !target.empty()) {
            // 提交后把输入框回写为规范化 ID（如 stone → minecraft:stone），方便确认与再次编辑
            std::snprintf(s_input, sizeof(s_input), "%s", target.c_str());
            if (target == current) {
                // 与当前方块相同：不提交，避免无意义地重设方块（可能重建方块实体）
                sameAsCurrent = true;
            } else {
                edit::Request r;
                r.kind = edit::Request::Kind::SetBlock;
                r.pos  = BlockPos(info.x, info.y, info.z);
                r.dim  = w.dimId;
                r.text = target;
                edit::submit(std::move(r));
                s_forceRefresh = true;
            }
        }
        std::string result = edit::lastResult();
        if (sameAsCurrent) {
            ImGui::SameLine();
            ui::TextDisabled("与当前方块相同，未提交。");
        } else if (!result.empty()) {
            ImGui::SameLine();
            ui::Text("%s", result.c_str());
        }
        ImGui::Separator();
    } else {
        ui::Text("编辑仅限单人世界（多人联机编辑在后续版本）。");
        ImGui::Separator();
    }

    // ---- 方块实体 NBT（树形编辑 / SNBT 文本），数据来自快照 ----
    static uint64_t    s_lastGen   = 0;
    static int         s_frame     = 0;
    static int         s_reloadAt  = -1;
    static SnbtEditor  s_snbt;
    static NbtTreeView s_tree;

    ++s_frame;

    // 新的快照 generation → 刷新编辑器内容（写入后 delayed 刷新也走这里）
    if (info.generation != s_lastGen) {
        s_lastGen = info.generation;
        if (info.hasBlockEntity) {
            bool ok = s_tree.loadFromSnbt(info.nbt);
            s_snbt.setText(info.nbt);
            diag::log("BlockInspector: load snapshot gen=%llu be=1 len=%zu treeOk=%d", (unsigned long long)info.generation, info.nbt.size(), ok ? 1 : 0);
        } else {
            s_tree.clear();
            s_snbt.clear();
        }
    }

    // 写入后延迟刷新
    if (s_reloadAt >= 0 && s_frame >= s_reloadAt) {
        s_reloadAt = -1;
        snap::requestBlock(info.x, info.y, info.z);
    }

    if (!info.hasBlockEntity) {
        ui::Text("方块实体: 无");
        return;
    }

    // ---- 方块实体编辑区：再次显示该方块的预览图并明确标注为“方块预览”（编辑下方 NBT 时仍可对照）----
    ImGui::Separator();
    ImVec2 const bePreviewPos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(kBlockEntityPreviewSize, kBlockEntityPreviewSize));
    drawIconSlot(ImGui::GetWindowDrawList(), previewTex, bePreviewPos, kBlockEntityPreviewSize, 8.0f);
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::BeginGroup();
    ui::Text("方块实体 NBT 编辑");
    ui::Text("方块预览: %s", zh.c_str());
    ui::TextDisabled("ID: %s", blockId.c_str());
    ImGui::EndGroup();
    finishIconTextRow(bePreviewPos, kBlockEntityPreviewSize);

    if (sp) {
        if (ImGui::BeginTabBar("nbtEditMode")) {
            if (ImGui::BeginTabItem("树形编辑")) {
                UiTheme::pushAccentButton();
                bool const doWriteTree = ui::Button("写入 NBT##tree");
                UiTheme::popAccentButton();
                if (doWriteTree) {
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
                UiTheme::pushAccentButton();
                bool const doReadTree = ui::Button("重新读取##tree");
                UiTheme::popAccentButton();
                if (doReadTree) {
                    snap::requestBlock(info.x, info.y, info.z);
                }
                bool const readHovered = !hints::inlineDesc() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
                std::string result = edit::lastResult();
                if (!result.empty()) {
                    ImGui::SameLine();
                    ui::Text("%s", result.c_str());
                }
                if (!s_tree.loaded()) {
                    ui::TextColored(UiTheme::getInstance().errText(), "树形解析失败：请切换到「SNBT 文本」页签查看原始数据。");
                }
                // 提示放在本页签 ui:: 控件之后（避免提示框干扰后续换行测量）
                if (readHovered) hints::tooltip("重新读取：重新采集该方块实体的最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
                s_tree.draw();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("SNBT 文本")) {
                // 标题缩短为一行可容纳的长度（大字号 / 窄窗口下不裁切）；“改完点写入”由下方按钮与提示说明
                ui::Text("高级：直接编辑 SNBT 文本:");
                if (hints::inlineDesc()) {
                    ui::TextColored(UiTheme::getInstance().warnText(), "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改；文本自动按窗口宽度换行。");
                } else {
                    ImGui::SameLine();
                    hints::hintIcon("提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改；文本自动按窗口宽度换行。", "##beRawHint");
                }
                float const rawH = std::max(220.0f, ImGui::GetFontSize() * 12.0f);
                s_snbt.draw("##beNbtRaw", rawH);
                UiTheme::pushAccentButton();
                bool const doWriteRaw = ui::Button("写入 NBT##raw");
                UiTheme::popAccentButton();
                if (doWriteRaw) {
                    edit::Request r;
                    r.kind = edit::Request::Kind::LoadNbt;
                    r.pos  = BlockPos(info.x, info.y, info.z);
                    r.dim  = w.dimId;
                    r.text = s_snbt.raw();
                    edit::submit(std::move(r));
                    s_reloadAt = s_frame + 30;
                }
                ImGui::SameLine();
                UiTheme::pushAccentButton();
                bool const doReadRaw = ui::Button("重新读取##raw");
                UiTheme::popAccentButton();
                if (doReadRaw) {
                    snap::requestBlock(info.x, info.y, info.z);
                }
                bool const readHovered = !hints::inlineDesc() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
                std::string result = edit::lastResult();
                if (!result.empty()) {
                    ImGui::SameLine();
                    ui::Text("%s", result.c_str());
                }
                if (readHovered) hints::tooltip("重新读取：重新采集该方块实体的最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    } else {
        ui::Text("方块实体 NBT（只读）:");
        ImGui::BeginChild("beNbt", ImVec2(0, 0), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", info.nbt.c_str());
        ImGui::EndChild();
    }
}

} // namespace bedieditor
