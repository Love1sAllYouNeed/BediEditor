#include "ui/PlayerPanel.h"
#include "ui/GameAssets.h"
#include "ui/UiHints.h"
#include "ui/UiLayout.h"
#include "ui/UiTheme.h"

#include "diag/Log.h"
#include "world/EditQueue.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <cstdio>
#include <string>

namespace bedieditor {

namespace {

constexpr float kPlayerIconSize = 64.0f;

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

PlayerPanel& PlayerPanel::getInstance() {
    static PlayerPanel instance;
    return instance;
}

void PlayerPanel::draw() {
    auto& w = world();
    if (!w.inWorld) {
        ImGui::TextUnformatted("未在世界中。");
        return;
    }
    if (!snap::singlePlayer()) {
        ImGui::TextUnformatted("玩家编辑仅支持单人世界。");
        return;
    }

    ++mFrame;
    if (!mHasRequested || mFrame % 60 == 0) {
        mHasRequested = true;
        snap::requestLocalPlayer();
    }

    auto lp = snap::localPlayer();
    if (!lp.valid) {
        ImGui::TextUnformatted("读取玩家信息中…");
        return;
    }

    // ---- 玩家标题：玩家外观图 + “玩家” + 玩家名 + ID + 坐标/维度/RuntimeID/生命 ----
    std::string const displayName = lp.name.empty() ? std::string("(未知)") : lp.name;
    ImVec2 const      headerPos   = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(kPlayerIconSize, kPlayerIconSize));
    ImTextureID const playerTex = assets::entityIcon("minecraft:player", true);
    drawIconSlot(ImGui::GetWindowDrawList(), playerTex, headerPos, kPlayerIconSize, 8.0f);
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::BeginGroup();
    ui::Text("玩家: %s", displayName.c_str());
    ui::TextDisabled("ID: minecraft:player");
    ui::Text("坐标: (%.1f, %.1f, %.1f)   维度: %d", lp.x, lp.y, lp.z, lp.dim);
    ui::Text("RuntimeID: %llu   生命: %.0f", (unsigned long long)lp.runtimeId, lp.health);
    ImGui::EndGroup();
    finishIconTextRow(headerPos, kPlayerIconSize);

    ImGui::Separator();

    // ---- 请求/载入玩家 NBT 快照 ----
    ++mEditFrame;
    bool needRequest = (mLoadedFor != lp.runtimeId) || (mReloadAt >= 0 && mEditFrame >= mReloadAt);
    if (needRequest) {
        mLoadedFor = lp.runtimeId;
        mReloadAt  = -1;
        snap::requestEntityNbt(lp.runtimeId);
    }
    auto nbt = snap::entityNbt();
    if (nbt.runtimeId == lp.runtimeId && nbt.generation != mLoadedGen) {
        mLoadedGen = nbt.generation;
        if (nbt.valid) {
            bool ok = mTree.loadFromSnbt(nbt.nbt);
            mSnbt.setText(nbt.nbt);
            diag::log(
                "PlayerPanel: load player nbt id=%llu len=%zu treeOk=%d",
                (unsigned long long)lp.runtimeId,
                nbt.nbt.size(),
                ok ? 1 : 0
            );
        } else {
            mTree.clear();
            mSnbt.clear();
            diag::log("PlayerPanel: player nbt invalid id=%llu", (unsigned long long)lp.runtimeId);
        }
    }

    if (hints::inlineDesc()) ui::TextDisabled("提示：修改 NBT 前建议先导出备份（详见「关于」）。");

    std::string result = edit::lastResult();
    if (!result.empty()) {
        ui::Text("%s", result.c_str());
    }

    if (ImGui::BeginTabBar("playerNbtTabs")) {
        if (ImGui::BeginTabItem("树形编辑")) {
            UiTheme::pushAccentButton();
                bool const doWrite = ui::Button("写入 NBT##ptree");
                UiTheme::popAccentButton();
                if (doWrite) {
                if (mTree.loaded()) {
                    edit::Request r;
                    r.kind     = edit::Request::Kind::LoadEntityNbt;
                    r.entityId = lp.runtimeId;
                    r.text     = mTree.toSnbt();
                    diag::log("PlayerPanel: write player NBT id=%llu len=%zu", (unsigned long long)lp.runtimeId, r.text.size());
                    edit::submit(std::move(r));
                    mTree.clearDirty();
                    mReloadAt = mEditFrame + 30;
                } else {
                    diag::log("PlayerPanel: write skipped, tree not loaded");
                }
            }
            // 先记录写按钮的悬停态，再画“重新读取”，避免在 SameLine 之间弹提示框干扰换行测量
            bool const writeHovered = !hints::inlineDesc() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
            ImGui::SameLine();
            UiTheme::pushAccentButton();
                bool const doRead = ui::Button("重新读取##ptree");
                UiTheme::popAccentButton();
                if (doRead) {
                snap::requestEntityNbt(lp.runtimeId);
            }
            bool const readHovered = !hints::inlineDesc() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
            if (writeHovered) hints::tooltip("修改 NBT 前建议先导出备份（详见「关于」）；写入会覆盖服务端当前玩家 NBT。");
            if (readHovered) hints::tooltip("重新读取：重新采集玩家最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
            mTree.draw();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("SNBT 文本")) {
            if (hints::inlineDesc()) {
                ui::TextColored(UiTheme::getInstance().warnText(), "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改；文本自动按窗口宽度换行（写入时去掉字符串外换行）。");
            } else {
                hints::hintIcon("提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改；文本自动按窗口宽度换行（写入时去掉字符串外换行）。", "##playerRawHint");
            }
            float const rawH = std::max(200.0f, ImGui::GetFontSize() * 12.0f);
            mSnbt.draw("##playerNbtRaw", rawH);
            UiTheme::pushAccentButton();
                bool const doWrite = ui::Button("写入 NBT##praw");
                UiTheme::popAccentButton();
                if (doWrite) {
                edit::Request r;
                r.kind     = edit::Request::Kind::LoadEntityNbt;
                r.entityId = lp.runtimeId;
                r.text     = mSnbt.raw();
                edit::submit(std::move(r));
                mReloadAt = mEditFrame + 30;
            }
            ImGui::SameLine();
            UiTheme::pushAccentButton();
                bool const doRead = ui::Button("重新读取##praw");
                UiTheme::popAccentButton();
                if (doRead) {
                snap::requestEntityNbt(lp.runtimeId);
            }
            hints::tipLast("重新读取：重新采集玩家最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

} // namespace bedieditor
