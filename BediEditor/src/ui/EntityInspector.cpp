#include "ui/EntityInspector.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"

#include "diag/Log.h"
#include "world/EditQueue.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <string>

namespace bedieditor {

EntityInspector& EntityInspector::getInstance() {
    static EntityInspector instance;
    return instance;
}

void EntityInspector::draw() {
    auto& w = world();
    if (!w.inWorld) {
        ImGui::TextUnformatted("未在世界中。");
        return;
    }
    if (!snap::singlePlayer()) {
        ImGui::TextUnformatted("实体查看/编辑仅支持单人世界（联机暂不支持）。");
        return;
    }

    ++mFrame;
    if (!mHasList || mFrame % 60 == 0) {
        mHasList = true;
        snap::requestEntityList();
    }

    auto list = snap::entities();
    ImGui::Text("附近实体（64 格内，共 %zu 个，含玩家）", list.size());

    // ---- 左：列表 ----
    ImGui::BeginChild("entityList", ImVec2(ImGui::GetContentRegionAvail().x * 0.42f, 0), ImGuiChildFlags_Borders);
    for (auto const& e : list) {
        char label[256];
        std::snprintf(
            label,
            sizeof(label),
            "%s%s (%.0fm)##e%llu",
            e.isPlayer ? "[玩家] " : "",
            e.typeName.c_str(),
            e.dist,
            (unsigned long long)e.runtimeId
        );
        bool selected = (mSelectedId == e.runtimeId);
        if (ImGui::Selectable(label, selected)) {
            mSelectedId = e.runtimeId;
        }
    }
    if (list.empty()) {
        ImGui::TextUnformatted("附近没有实体。");
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // ---- 右：详情 + 编辑 ----
    ImGui::BeginGroup();

    if (mSelectedId == 0) {
        ImGui::TextUnformatted("点击左侧实体查看/编辑。");
        ImGui::EndGroup();
        return;
    }

    bool                              found    = false;
    bool                              isPlayer = false;
    std::string                       typeName, nameTag;
    float                             ex = 0, ey = 0, ez = 0;
    for (auto const& e : list) {
        if (e.runtimeId == mSelectedId) {
            found    = true;
            isPlayer = e.isPlayer;
            typeName = e.typeName;
            nameTag  = e.nameTag;
            ex       = e.x;
            ey       = e.y;
            ez       = e.z;
            break;
        }
    }

    ImGui::Text("类型: %s%s", isPlayer ? "[玩家] " : "", typeName.empty() ? "?" : typeName.c_str());
    if (!nameTag.empty()) {
        ImGui::Text("名称: %s", nameTag.c_str());
    }
    ImGui::Text("坐标: (%.1f, %.1f, %.1f)", ex, ey, ez);
    ImGui::Text("RuntimeID: %llu", (unsigned long long)mSelectedId);

    // ---- 请求/载入实体 NBT 快照（主线程采集）----
    ++mEditFrame;
    bool needRequest = (mLoadedFor != mSelectedId) || (mReloadAt >= 0 && mEditFrame >= mReloadAt);
    if (needRequest) {
        mLoadedFor = mSelectedId;
        mReloadAt  = -1;
        snap::requestEntityNbt(mSelectedId);
    }
    auto nbt = snap::entityNbt();
    if (nbt.runtimeId == mSelectedId && nbt.generation != mLoadedGen) {
        mLoadedGen = nbt.generation;
        if (nbt.valid) {
            bool ok = mTree.loadFromSnbt(nbt.nbt);
            std::snprintf(mRawBuf, sizeof(mRawBuf), "%s", nbt.nbt.c_str());
            diag::log(
                "EntityInspector: load entity nbt id=%llu len=%zu treeOk=%d",
                (unsigned long long)mSelectedId,
                nbt.nbt.size(),
                ok ? 1 : 0
            );
        } else {
            mTree.clear();
            mRawBuf[0] = 0;
            diag::log("EntityInspector: entity nbt invalid id=%llu", (unsigned long long)mSelectedId);
        }
    }

    if (!isPlayer) {
        if (ImGui::Button("传送到我")) {
            edit::Request r;
            r.kind      = edit::Request::Kind::TeleportEntity;
            r.entityId  = mSelectedId;
            r.target    = Vec3{w.playerX, w.playerY, w.playerZ};
            r.targetDim = w.dimId;
            edit::submit(std::move(r));
        }
        ImGui::SameLine();
        if (ImGui::Button("移除实体")) {
            edit::Request r;
            r.kind     = edit::Request::Kind::RemoveEntity;
            r.entityId = mSelectedId;
            edit::submit(std::move(r));
            mSelectedId = 0;
            mLoadedFor  = 0;
            mLoadedGen  = 0;
            ImGui::EndGroup();
            return;
        }
        ImGui::SameLine();
    } else {
        if (hints::inlineDesc()) {
            ImGui::TextDisabled("玩家不可传送/移除，可编辑 NBT。");
            ImGui::SameLine();
        }
    }
    std::string result = edit::lastResult();
    if (!result.empty()) {
        ImGui::TextUnformatted(result.c_str());
    }

    // ---- 实体 NBT 编辑（树形 / SNBT），数据来自快照 ----
    if (ImGui::BeginTabBar("entityNbtTabs")) {
        if (ImGui::BeginTabItem("树形编辑")) {
            if (ImGui::Button("写入 NBT##etree")) {
                if (mTree.loaded()) {
                    edit::Request r;
                    r.kind     = edit::Request::Kind::LoadEntityNbt;
                    r.entityId = mSelectedId;
                    r.text     = mTree.toSnbt();
                    diag::log("EntityInspector: write entity NBT id=%llu len=%zu", (unsigned long long)mSelectedId, r.text.size());
                    edit::submit(std::move(r));
                    mTree.clearDirty();
                    mReloadAt = mEditFrame + 30;
                } else {
                    diag::log("EntityInspector: write skipped, tree not loaded");
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("重新读取##etree")) {
                snap::requestEntityNbt(mSelectedId);
            }
            hints::tipLast("重新读取：重新采集该实体的最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
            mTree.draw();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("SNBT 文本")) {
            if (hints::inlineDesc()) {
                ImGui::TextColored(UiTheme::getInstance().warnText(), "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改。");
            } else {
                hints::hintIcon("提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改。", "##entityRawHint");
            }
            ImGui::InputTextMultiline("##entityNbtRaw", mRawBuf, sizeof(mRawBuf), ImVec2(-1, 200.0f));
            if (ImGui::Button("写入 NBT##eraw")) {
                edit::Request r;
                r.kind     = edit::Request::Kind::LoadEntityNbt;
                r.entityId = mSelectedId;
                r.text     = mRawBuf;
                edit::submit(std::move(r));
                mReloadAt = mEditFrame + 30;
            }
            ImGui::SameLine();
            if (ImGui::Button("重新读取##eraw")) {
                snap::requestEntityNbt(mSelectedId);
            }
            hints::tipLast("重新读取：重新采集该实体的最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::EndGroup();
}

} // namespace bedieditor
