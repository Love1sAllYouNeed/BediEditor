#include "ui/EntityInspector.h"
#include "ui/GameAssets.h"
#include "ui/UiHints.h"
#include "ui/UiLayout.h"
#include "ui/UiTheme.h"

#include "diag/Log.h"
#include "world/EditQueue.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>

namespace bedieditor {

namespace {

constexpr float kListIconSize   = 40.0f; // 列表行外观图（36–40 px）
constexpr float kHeaderIconSize = 64.0f; // 详情页外观图

float textWidth(ImFont* font, float size, char const* text) {
    if (!font || !text || !*text) return 0.0f;
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
}

// 按像素宽度截断 UTF-8 文本并追加省略号（窄列表行用；完整内容由悬停提示给出）
std::string truncateToWidth(ImFont* font, float size, std::string const& text, float maxWidth) {
    if (!font || text.empty() || maxWidth <= 0.0f) return {};
    char const* const begin = text.c_str();
    char const* const end   = begin + text.size();
    if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, begin, end).x <= maxWidth) return text;
    float const ellW  = font->CalcTextSizeA(size, FLT_MAX, 0.0f, "…").x;
    float const avail = maxWidth - ellW;
    if (avail <= 0.0f) return {};
    size_t cut = 0;
    for (size_t i = 0; i < text.size();) {
        unsigned char const c = static_cast<unsigned char>(text[i]);
        size_t              len = 1;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > text.size()) break;
        if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, begin, begin + i + len).x > avail) break;
        cut = i + len;
        i += len;
    }
    if (cut == 0) return {};
    return text.substr(0, cut) + "…";
}

// 图标槽：圆角深色底（与 GameAssets::iconWidget 同色）+ 图标（tex==0 时 GameAssets 自绘“?”占位）+ 细边
constexpr ImU32 kIconSlotBg = IM_COL32(18, 20, 26, 150);

void drawIconSlot(ImDrawList* dl, ImTextureID tex, ImVec2 pMin, float size, float rounding) {
    if (!dl) return;
    ImVec2 const pMax(pMin.x + size, pMin.y + size);
    assets::drawIcon(dl, tex, pMin, pMax, rounding, kIconSlotBg, true);
    dl->AddRect(pMin, pMax, ImGui::GetColorU32(ImGuiCol_Border), rounding, 0, 1.0f);
}

// 组内文字行数较少或字号较小时，EndGroup 后的光标可能仍在图标高度内（压住图标）；
// 这里把光标推到图标下方，保证后续控件不会与图标重叠。
void finishIconTextRow(ImVec2 const& iconPos, float iconSize) {
    float const  minY = iconPos.y + iconSize + ImGui::GetStyle().ItemSpacing.y;
    ImVec2 const cur  = ImGui::GetCursorScreenPos();
    if (cur.y < minY) {
        ImGui::SetCursorScreenPos(ImVec2(cur.x, minY));
    }
}

std::string formatDistance(float dist) {
    if (!(dist >= 0.0f)) return "-";
    if (dist < 1.0f) return "<1m";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.0fm", dist);
    return buf;
}

struct RowLabels {
    std::string zh;    // 中文名（玩家固定为“玩家”）
    std::string badge; // 主标题：玩家行 “[玩家]”，其它行中文名
    std::string id;    // 实体 ID（如 minecraft:zombie）
};

RowLabels makeRowLabels(snap::EntityInfo const& e) {
    RowLabels l;
    if (e.isPlayer) {
        l.zh    = "玩家";
        l.badge = "[玩家]";
        l.id    = e.typeName.empty() ? std::string("minecraft:player") : e.typeName;
    } else {
        l.zh = assets::entityZh(e.typeName);
        if (l.zh.empty()) l.zh = "未知实体";
        l.badge = l.zh;
        l.id    = e.typeName.empty() ? std::string("?") : e.typeName;
    }
    return l;
}

std::string entityTooltip(snap::EntityInfo const& e, RowLabels const& l) {
    std::string s;
    if (e.isPlayer) {
        s += "[玩家]";
        if (!e.nameTag.empty()) {
            s += ' ';
            s += e.nameTag;
        }
    } else {
        s += l.zh;
    }
    s += "\nID: ";
    s += l.id;
    if (!e.isPlayer && !e.nameTag.empty()) {
        s += "\n名称: ";
        s += e.nameTag;
    }
    s += "\n距离: ";
    s += formatDistance(e.dist);
    char buf[160];
    std::snprintf(
        buf,
        sizeof(buf),
        "\n坐标: (%.1f, %.1f, %.1f)\nRuntimeID: %llu",
        e.x,
        e.y,
        e.z,
        (unsigned long long)e.runtimeId
    );
    s += buf;
    return s;
}

// 列表行：Selectable 负责点击/键盘/命中，背景与内容自绘（圆角高亮 + 图标 + 中文名 + ID + 距离）
bool drawEntityRow(snap::EntityInfo const& e, bool selected, bool allowTooltip) {
    RowLabels const labels = makeRowLabels(e);
    ImFont* const   font   = ImGui::GetFont();
    float const     fs     = ImGui::GetFontSize();
    if (!font || fs <= 0.0f) return false;

    float const lineH   = ImGui::GetTextLineHeight();
    float const idSize  = std::max(11.0f, fs * 0.80f); // ID / 距离：小号次要文字
    float const idLineH = font->CalcTextSizeA(idSize, FLT_MAX, 0.0f, "Ag").y;
    float const textH   = lineH + 2.0f + idLineH;
    float const rowH    = std::max(kListIconSize + 12.0f, textH + 12.0f);
    float const rowW    = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    ImVec2 const rowMin = ImGui::GetCursorScreenPos();
    ImVec2 const rowMax(rowMin.x + rowW, rowMin.y + rowH);

    char rowId[48];
    std::snprintf(rowId, sizeof(rowId), "##entityRow%llu", (unsigned long long)e.runtimeId);

    // Selectable 保留点击/键盘导航语义；高亮改由下方自绘（圆角 + 选中左侧主题色条）
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    bool const clicked = ImGui::Selectable(rowId, selected, ImGuiSelectableFlags_None, ImVec2(0.0f, rowH));
    bool const hovered = ImGui::IsItemHovered();
    bool const active  = ImGui::IsItemActive();
    bool const focused = ImGui::IsItemFocused();
    ImGui::PopStyleColor(3);

    UiTheme&          theme = UiTheme::getInstance();
    ImDrawList* const dl    = ImGui::GetWindowDrawList();
    constexpr float   kRowRounding = 6.0f;
    if (selected) {
        dl->AddRectFilled(rowMin, rowMax, theme.selectionRowColor(), kRowRounding);
        // 左侧主题色指示条
        dl->AddRectFilled(
            ImVec2(rowMin.x, rowMin.y + 7.0f),
            ImVec2(rowMin.x + 3.0f, rowMax.y - 7.0f),
            theme.accentU32(0.95f),
            1.5f
        );
        if (hovered || active || focused) {
            dl->AddRect(rowMin, rowMax, theme.accentU32(0.60f), kRowRounding, 0, 1.0f);
        }
    } else if (active) {
        ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
        c.w *= 0.78f;
        dl->AddRectFilled(rowMin, rowMax, ImGui::GetColorU32(c), kRowRounding);
    } else if (hovered) {
        ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered);
        c.w *= 0.60f;
        dl->AddRectFilled(rowMin, rowMax, ImGui::GetColorU32(c), kRowRounding);
    }
    if (focused && !selected) {
        dl->AddRect(rowMin, rowMax, theme.accentU32(0.85f), kRowRounding, 0, 1.5f);
    }

    // 外观图：玩家固定用玩家图；普通实体用 typeName（每帧调用，GameAssets 内部懒加载/缓存）
    ImVec2 const      iconMin(rowMin.x + 8.0f, rowMin.y + (rowH - kListIconSize) * 0.5f);
    ImTextureID const tex = assets::entityIcon(e.isPlayer ? "minecraft:player" : e.typeName, e.isPlayer);
    drawIconSlot(dl, tex, iconMin, kListIconSize, 8.0f);

    float const textX = iconMin.x + kListIconSize + 10.0f;
    float const textW = rowMax.x - 8.0f - textX;
    if (textW > 12.0f) {
        float const topY   = rowMin.y + (rowH - textH) * 0.5f;
        float const line2Y = topY + lineH + 2.0f;
        ImU32 const colText  = ImGui::GetColorU32(ImGuiCol_Text);
        ImU32 const colMuted = ImGui::GetColorU32(ImGuiCol_TextDisabled);

        // 距离放在第二行右侧（与 ID 同一行），第一行整宽留给中文名/玩家名，窄列表下名称更完整
        std::string const distStr  = formatDistance(e.dist);
        float const       distW    = textWidth(font, idSize, distStr.c_str());
        bool const        showDist = distW <= textW - 36.0f; // 留出至少约 36px 给 ID
        float const       line1W   = textW;

        dl->PushClipRect(ImVec2(textX - 1.0f, rowMin.y), ImVec2(rowMax.x - 5.0f, rowMax.y), true);

        if (e.isPlayer) {
            // 玩家行：[玩家] + 玩家名（有则显示；放不下时先缩为小号，再截断，完整名见悬停提示）
            float const badgeW = textWidth(font, fs, labels.badge.c_str());
            dl->AddText(font, fs, ImVec2(textX, topY), colText, labels.badge.c_str());
            if (!e.nameTag.empty() && line1W > badgeW + 14.0f) {
                float const avail = line1W - badgeW - 6.0f;
                if (textWidth(font, fs, e.nameTag.c_str()) <= avail) {
                    dl->AddText(font, fs, ImVec2(textX + badgeW + 6.0f, topY), colText, e.nameTag.c_str());
                } else {
                    std::string const tag = truncateToWidth(font, idSize, e.nameTag, avail);
                    if (!tag.empty()) {
                        dl->AddText(
                            font,
                            idSize,
                            ImVec2(textX + badgeW + 6.0f, topY + (lineH - idLineH) * 0.5f),
                            colMuted,
                            tag.c_str()
                        );
                    }
                }
            }
        } else {
            // 普通实体：中文名 + 名称标签（若有空间）；中文名放不下时截断，完整名见悬停提示
            std::string const zh = truncateToWidth(font, fs, labels.zh, line1W);
            if (!zh.empty()) {
                dl->AddText(font, fs, ImVec2(textX, topY), colText, zh.c_str());
                if (!e.nameTag.empty() && zh == labels.zh) {
                    float const zhW = textWidth(font, fs, zh.c_str());
                    float const rem = line1W - zhW - 8.0f;
                    if (rem > 10.0f) {
                        std::string const tag = truncateToWidth(font, idSize, e.nameTag, rem);
                        if (!tag.empty()) {
                            dl->AddText(
                                font,
                                idSize,
                                ImVec2(textX + zhW + 8.0f, topY + (lineH - idLineH) * 0.5f),
                                colMuted,
                                tag.c_str()
                            );
                        }
                    }
                }
            }
        }

        // 第二行：实体 ID（小号、次要色）+ 右侧距离
        std::string const idText = truncateToWidth(font, idSize, labels.id, showDist ? textW - distW - 8.0f : textW);
        if (!idText.empty()) {
            dl->AddText(font, idSize, ImVec2(textX, line2Y), colMuted, idText.c_str());
        }
        if (showDist) {
            dl->AddText(font, idSize, ImVec2(textX + textW - distW, line2Y), colMuted, distStr.c_str());
        }
        dl->PopClipRect();
    }

    if (allowTooltip && hovered && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        hints::tooltip(entityTooltip(e, labels).c_str());
    }
    return clicked;
}

} // namespace

EntityInspector& EntityInspector::getInstance() {
    static EntityInspector instance;
    return instance;
}

void EntityInspector::draw() {
    auto& w = world();
    if (!w.inWorld) {
        mScrollActive = false;
        mListHovered  = false;
        ImGui::TextUnformatted("未在世界中。");
        return;
    }
    if (!snap::singlePlayer()) {
        mScrollActive = false;
        mListHovered  = false;
        ImGui::TextUnformatted("实体查看/编辑仅支持单人世界（联机暂不支持）。");
        return;
    }

    // 切到别的页签再回来时（中间至少隔了一帧）：列表子窗口的滚动位置已被 ImGui 重置，
    // 这里同步重置缓动状态，避免用旧的滚动位置/悬停态造成回跳。
    uint64_t const nowFrame = static_cast<uint64_t>(ImGui::GetFrameCount());
    if (nowFrame > mLastDrawFrame + 1) {
        mScrollActive  = false;
        mListHovered   = false;
        mScrollShown   = 0.0f;
        mScrollTarget  = 0.0f;
        mLastScroll    = 0.0f;
        mLastScrollMax = 0.0f;
    }
    mLastDrawFrame = nowFrame;


    ++mFrame;
    if (!mHasList || mFrame % 60 == 0) {
        mHasList = true;
        snap::requestEntityList();
    }

    auto list = snap::entities();
    ui::Text("附近实体（64 格内，共 %zu 个，含玩家）", list.size());

    // ---- 实体列表平滑滚动（同 NbtTreeView：SetNextWindowScroll + 滚轮缓动到目标位置）----
    // SetScrollY 在下一帧才生效；这里用 SetNextWindowScroll 在 BeginChild 前指定本帧位置，
    // 避免 ImGui 先把滚轮量硬跳一帧、再被缓动拉回。
    bool const smoothScroll    = UiTheme::getInstance().animScroll();
    bool       applyNextScroll = false;
    {
        ImGuiIO& io = ImGui::GetIO();
        // 文本输入中 / 有弹窗打开：不响应滚轮，并中止残余缓动（保持当前滚动位置）
        bool const blocked  = io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
        bool const wheelNow = smoothScroll && mListHovered && io.MouseWheel != 0.0f && !blocked;
        if (smoothScroll) {
            if (blocked) {
                mScrollActive = false;
            } else if (wheelNow) {
                if (!mScrollActive) {
                    mScrollActive = true;
                    mScrollShown  = mLastScroll;
                    mScrollTarget = mLastScroll;
                }
                mScrollTarget = std::clamp(mScrollTarget - io.MouseWheel * (ImGui::GetFontSize() * 3.0f), 0.0f, mLastScrollMax);
            } else if (mScrollActive && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                // 按住左键（拖滚动条 / 点行）：让位给原生滚动
                mScrollActive = false;
            }
            if (mScrollActive) {
                mScrollTarget = std::clamp(mScrollTarget, 0.0f, mLastScrollMax);
                float const k = 1.0f - std::exp(-UiTheme::getInstance().dt() * 14.0f);
                mScrollShown += (mScrollTarget - mScrollShown) * k;
                if (std::fabs(mScrollTarget - mScrollShown) < 0.35f) {
                    mScrollShown  = mScrollTarget;
                    mScrollActive = false;
                }
                mScrollShown    = std::clamp(mScrollShown, 0.0f, mLastScrollMax);
                applyNextScroll = true;
                ImGui::SetNextWindowScroll(ImVec2(0.0f, mScrollShown));
            }
        } else {
            mScrollActive = false;
        }
    }

    // ---- 左：列表 ----
    ImGui::BeginChild("entityList", ImVec2(ImGui::GetContentRegionAvail().x * 0.42f, 0), ImGuiChildFlags_Borders);
    mListHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
                && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
    {
        // 记录本帧实际滚动位置（下一帧缓动基准）；未在缓动时跟随 ImGui 原生滚动
        float const actual = ImGui::GetScrollY();
        mLastScroll        = actual;
        if (!smoothScroll || (!mScrollActive && !applyNextScroll)) {
            mScrollShown = mScrollTarget = actual;
        }
    }
    {
        bool const allowTooltip = !mScrollActive && ImGui::GetIO().MouseWheel == 0.0f;
        for (auto const& e : list) {
            bool const selected = (mSelectedId == e.runtimeId);
            if (drawEntityRow(e, selected, allowTooltip) && mSelectedId != e.runtimeId) {
                // 切换选中：清空上一实体的 NBT 编辑内容，避免新快照到达前把旧实体数据写回新实体
                mSelectedId = e.runtimeId;
                mLoadedFor  = 0;
                mLoadedGen  = 0;
                mReloadAt   = -1;
                mTree.clear();
                mSnbt.clear();
            }
        }
    }
    if (list.empty()) {
        ImGui::TextUnformatted("附近没有实体。");
    }
    mLastScrollMax = std::max(0.0f, ImGui::GetScrollMaxY());
    ImGui::EndChild();

    ImGui::SameLine();

    // ---- 右：详情 + 编辑 ----
    ImGui::BeginGroup();

    if (mSelectedId == 0) {
        ImGui::TextUnformatted("点击左侧实体查看/编辑。");
        ImGui::EndGroup();
        return;
    }

    // 选中实体信息：优先本帧列表；若列表刷新后实体离开 64 格范围，则沿用上次缓存（NBT 仍按 runtimeId 读写）
    bool        found    = false;
    bool        isPlayer = false;
    std::string typeName, nameTag;
    float       ex = 0.0f, ey = 0.0f, ez = 0.0f, edist = 0.0f;
    for (auto const& e : list) {
        if (e.runtimeId == mSelectedId) {
            found    = true;
            isPlayer = e.isPlayer;
            typeName = e.typeName;
            nameTag  = e.nameTag;
            ex       = e.x;
            ey       = e.y;
            ez       = e.z;
            edist    = e.dist;
            break;
        }
    }
    if (found) {
        mSelIsPlayer = isPlayer;
        mSelTypeName = typeName;
        mSelNameTag  = nameTag;
        mSelX        = ex;
        mSelY        = ey;
        mSelZ        = ez;
        mSelDist     = edist;
    } else {
        isPlayer = mSelIsPlayer;
        typeName = mSelTypeName;
        nameTag  = mSelNameTag;
        ex       = mSelX;
        ey       = mSelY;
        ez       = mSelZ;
        edist    = mSelDist;
    }

    // ---- 详情标题：大外观图 + 中文名 + 名称/ID/坐标/距离/RuntimeID ----
    std::string zh;
    if (isPlayer) {
        zh = "玩家";
    } else {
        zh = assets::entityZh(typeName);
        if (zh.empty()) zh = "未知实体";
    }
    std::string const id          = typeName.empty() ? (isPlayer ? std::string("minecraft:player") : std::string("?")) : typeName;
    std::string const displayName = isPlayer ? std::string("[玩家]") : zh;

    ImVec2 const headerPos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(kHeaderIconSize, kHeaderIconSize));
    ImTextureID const headTex = assets::entityIcon(isPlayer ? "minecraft:player" : typeName, isPlayer);
    drawIconSlot(ImGui::GetWindowDrawList(), headTex, headerPos, kHeaderIconSize, 8.0f);
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::BeginGroup();
    ui::Text("%s", displayName.c_str());
    if (isPlayer || !nameTag.empty()) {
        ui::Text("名称: %s", nameTag.empty() ? "(未知)" : nameTag.c_str());
    }
    ui::TextDisabled("ID: %s", id.c_str());
    ui::Text("坐标: (%.1f, %.1f, %.1f)   距离: %s", ex, ey, ez, formatDistance(edist).c_str());
    ui::TextDisabled("RuntimeID: %llu", (unsigned long long)mSelectedId);
    if (!found) {
        ui::TextColored(
            UiTheme::getInstance().warnText(),
            "该实体已不在附近 64 格列表中（上方为上次读取的信息，NBT 编辑仍按该 RuntimeID 进行）。"
        );
    }
    ImGui::EndGroup();
    finishIconTextRow(headerPos, kHeaderIconSize);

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
            mSnbt.setText(nbt.nbt);
            diag::log(
                "EntityInspector: load entity nbt id=%llu len=%zu treeOk=%d",
                (unsigned long long)mSelectedId,
                nbt.nbt.size(),
                ok ? 1 : 0
            );
        } else {
            mTree.clear();
            mSnbt.clear();
            diag::log("EntityInspector: entity nbt invalid id=%llu", (unsigned long long)mSelectedId);
        }
    }

    bool onButtonsLine = false;
    if (!isPlayer) {
        if (ui::Button("传送到我")) {
            edit::Request r;
            r.kind      = edit::Request::Kind::TeleportEntity;
            r.entityId  = mSelectedId;
            r.target    = Vec3{w.playerX, w.playerY, w.playerZ};
            r.targetDim = w.dimId;
            edit::submit(std::move(r));
        }
        ImGui::SameLine();
        if (ui::Button("移除实体")) {
            edit::Request r;
            r.kind     = edit::Request::Kind::RemoveEntity;
            r.entityId = mSelectedId;
            edit::submit(std::move(r));
            mSelectedId  = 0;
            mLoadedFor   = 0;
            mLoadedGen   = 0;
            mSelIsPlayer = false;
            mSelTypeName.clear();
            mSelNameTag.clear();
            mSelX = mSelY = mSelZ = mSelDist = 0.0f;
            ImGui::EndGroup();
            return;
        }
        onButtonsLine = true;
    } else {
        if (hints::inlineDesc()) {
            ui::TextDisabled("玩家不可传送/移除，可编辑 NBT。");
            onButtonsLine = true;
        }
    }
    std::string result = edit::lastResult();
    if (!result.empty()) {
        if (onButtonsLine) ImGui::SameLine();
        ui::Text("%s", result.c_str());
    }

    // ---- 实体 NBT 编辑（树形 / SNBT），数据来自快照 ----
    if (ImGui::BeginTabBar("entityNbtTabs")) {
        if (ImGui::BeginTabItem("树形编辑")) {
            UiTheme::pushAccentButton();
                bool const doWrite = ui::Button("写入 NBT##etree");
                UiTheme::popAccentButton();
                if (doWrite) {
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
            UiTheme::pushAccentButton();
                bool const doRead = ui::Button("重新读取##etree");
                UiTheme::popAccentButton();
                if (doRead) {
                snap::requestEntityNbt(mSelectedId);
            }
            hints::tipLast("重新读取：重新采集该实体的最新 NBT（建议每次编辑前先点一次，避免用旧数据覆盖）");
            mTree.draw();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("SNBT 文本")) {
            if (hints::inlineDesc()) {
                ui::TextColored(UiTheme::getInstance().warnText(), "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改；文本自动按窗口宽度换行（写入时去掉字符串外换行）。");
            } else {
                hints::hintIcon("提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改；文本自动按窗口宽度换行（写入时去掉字符串外换行）。", "##entityRawHint");
            }
            float const rawH = std::max(200.0f, ImGui::GetFontSize() * 12.0f);
            mSnbt.draw("##entityNbtRaw", rawH);
            UiTheme::pushAccentButton();
                bool const doWrite = ui::Button("写入 NBT##eraw");
                UiTheme::popAccentButton();
                if (doWrite) {
                edit::Request r;
                r.kind     = edit::Request::Kind::LoadEntityNbt;
                r.entityId = mSelectedId;
                r.text     = mSnbt.raw();
                edit::submit(std::move(r));
                mReloadAt = mEditFrame + 30;
            }
            ImGui::SameLine();
            UiTheme::pushAccentButton();
                bool const doRead = ui::Button("重新读取##eraw");
                UiTheme::popAccentButton();
                if (doRead) {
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
