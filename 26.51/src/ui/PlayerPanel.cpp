#include "ui/PlayerPanel.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"

#include "diag/Log.h"
#include "world/EditQueue.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <cstdio>
#include <string>

namespace bedieditor {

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

    ImGui::Text("玩家: %s", lp.name.empty() ? "(未知)" : lp.name.c_str());
    ImGui::Text("坐标: (%.1f, %.1f, %.1f)   维度: %d", lp.x, lp.y, lp.z, lp.dim);
    ImGui::Text("RuntimeID: %llu   生命: %.0f", (unsigned long long)lp.runtimeId, lp.health);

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
            std::snprintf(mRawBuf, sizeof(mRawBuf), "%s", nbt.nbt.c_str());
            diag::log(
                "PlayerPanel: load player nbt id=%llu len=%zu treeOk=%d",
                (unsigned long long)lp.runtimeId,
                nbt.nbt.size(),
                ok ? 1 : 0
            );
        } else {
            mTree.clear();
            mRawBuf[0] = 0;
            diag::log("PlayerPanel: player nbt invalid id=%llu", (unsigned long long)lp.runtimeId);
        }
    }

    if (hints::inlineDesc()) ImGui::TextDisabled("提示：修改 NBT 前建议先导出备份（详见「关于」）。");

    std::string result = edit::lastResult();
    if (!result.empty()) {
        ImGui::TextUnformatted(result.c_str());
    }

    if (ImGui::BeginTabBar("playerNbtTabs")) {
        if (ImGui::BeginTabItem("树形编辑")) {
            if (ImGui::Button("写入 NBT##ptree")) {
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
            hints::tipLast("修改 NBT 前建议先导出备份（详见「关于」）；写入会覆盖服务端当前玩家 NBT。");
            ImGui::SameLine();
            if (ImGui::Button("重新读取##ptree")) {
                snap::requestEntityNbt(lp.runtimeId);
            }
            hints::tipLast("重新读取：重新采集玩家最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
            mTree.draw();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("SNBT 文本")) {
            if (hints::inlineDesc()) {
                ImGui::TextColored(UiTheme::getInstance().warnText(), "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改。");
            } else {
                hints::hintIcon("提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改。", "##playerRawHint");
            }
            ImGui::InputTextMultiline("##playerNbtRaw", mRawBuf, sizeof(mRawBuf), ImVec2(-1, 220.0f));
            if (ImGui::Button("写入 NBT##praw")) {
                edit::Request r;
                r.kind     = edit::Request::Kind::LoadEntityNbt;
                r.entityId = lp.runtimeId;
                r.text     = mRawBuf;
                edit::submit(std::move(r));
                mReloadAt = mEditFrame + 30;
            }
            ImGui::SameLine();
            if (ImGui::Button("重新读取##praw")) {
                snap::requestEntityNbt(lp.runtimeId);
            }
            hints::tipLast("重新读取：重新采集玩家最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

} // namespace bedieditor
