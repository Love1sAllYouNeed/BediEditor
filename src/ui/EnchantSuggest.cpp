#include "ui/EnchantSuggest.h"

#include "ui/UiTheme.h"

#include <imgui.h>
#include <imgui_internal.h> // ImGuiInputTextState::SelectAll / ReloadUserBufAndSelectAll / InputTextDeactivatedState

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace bedieditor::enchsuggest {

namespace {

#include "EnchantIds.inc"

constexpr int   kMaxVisible = 9;
constexpr float kPad        = 8.0f;
constexpr float kWindowW    = 420.0f;
constexpr int   kMaxListH   = 280;

char const* const kHint = "上下键选择 · Tab/Enter 确认 · 点击应用 · 可按 ID / 拼音 / 标识符筛选";

std::string asciiLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string trimCopy(std::string const& s) {
    size_t a = 0, b = s.size();
    while (a < b && static_cast<unsigned char>(s[a]) <= ' ') ++a;
    while (b > a && static_cast<unsigned char>(s[b - 1]) <= ' ') --b;
    return s.substr(a, b - a);
}

bool isAllDigits(std::string const& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

bool writeBuf(char* buf, size_t bufSize, std::string const& s) {
    if (!buf || bufSize == 0 || s.size() + 1 > bufSize) return false;
    std::memcpy(buf, s.c_str(), s.size() + 1);
    return true;
}

int parseIntSafe(std::string const& raw, bool& ok) {
    std::string s = trimCopy(raw);
    ok = false;
    if (s.empty()) return 0;
    char* end = nullptr;
    long  v   = std::strtol(s.c_str(), &end, 10);
    if (!end || end == s.c_str()) return 0;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return 0;
    ok = true;
    return static_cast<int>(v);
}

std::vector<int> filterRows(std::string const& raw) {
    std::string q = asciiLower(trimCopy(raw));
    if (!q.empty() && q[0] == '#') q.erase(0, 1);

    std::vector<int> out;
    if (q.empty()) {
        out.reserve(kEnchantIdCount);
        for (int i = 0; i < static_cast<int>(kEnchantIdCount); ++i) out.push_back(i);
        return out;
    }
    if (q.rfind("minecraft:", 0) == 0) q.erase(0, 10);

    struct Hit {
        int idx;
        int rank;
    };
    std::vector<Hit> hits;
    bool const        numeric = isAllDigits(q);
    for (int i = 0; i < static_cast<int>(kEnchantIdCount); ++i) {
        auto const& e     = kEnchantIds[i];
        std::string idStr = std::to_string(e.id);
        std::string key   = asciiLower(e.key ? e.key : "");
        std::string zh    = e.zh ? e.zh : "";
        std::string py    = e.py ? e.py : "";
        std::string init  = e.init ? e.init : "";
        int         rank  = -1;
        if (numeric) {
            if (idStr == q) rank = 0;
            else if (idStr.rfind(q, 0) == 0) rank = 1;
        } else {
            if (key.rfind(q, 0) == 0 || zh.rfind(q, 0) == 0 || py.rfind(q, 0) == 0 || init.rfind(q, 0) == 0) rank = 0;
            else if (key.find(q) != std::string::npos || zh.find(q) != std::string::npos || py.find(q) != std::string::npos) rank = 1;
        }
        if (rank >= 0) hits.push_back({i, rank});
    }
    std::stable_sort(hits.begin(), hits.end(), [](Hit const& a, Hit const& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        return kEnchantIds[a.idx].id < kEnchantIds[b.idx].id;
    });
    out.reserve(hits.size());
    for (auto const& h : hits) out.push_back(h.idx);
    return out;
}

struct Geo {
    ImVec2    listMin{};
    ImVec2    listMax{};
    float     rowTopY  = 0.0f;
    float     rowLeft  = 0.0f;
    float     rowW     = 0.0f;
    float     rowH     = 0.0f;
    int       count    = 0;
    bool      valid    = false;
};

struct State {
    ImGuiID     inputId      = 0;
    bool        open         = false;
    bool        activePrev   = false;
    bool        suppress     = false;
    std::string suppressQuery;
    bool        ignoreBuf    = false;
    std::string initialBuf;
    int         lastValue    = 0;
    int         highlight    = 0;
    float       scrollY      = 0.0f;   // 动画显示中的滚动位置
    float       scrollTarget = 0.0f;   // 目标滚动位置（滚轮 / 键盘导航）
    bool        reveal       = true;   // 本帧需把高亮行滚入可见区
    std::string query;
    bool        filterReady  = false;
    std::vector<int> filtered;
    Geo         geo;
};

std::unordered_map<ImGuiID, State> gStates;
bool                               sWheelOverlay = false;

int rowIndexOfId(int id) {
    for (int i = 0; i < static_cast<int>(kEnchantIdCount); ++i) {
        if (kEnchantIds[i].id == id) return i;
    }
    return -1;
}

void ensureFilter(State& st, std::string const& buf) {
    std::string q = st.ignoreBuf ? std::string() : trimCopy(buf);
    if (st.filterReady && q == st.query) return;
    st.query        = q;
    st.filtered     = filterRows(q);
    st.filterReady  = true;
    st.highlight    = 0;
    st.scrollTarget = 0.0f;
    st.reveal       = true;
}

bool applyRow(State& st, int row, char* buf, size_t bufSize, ImGuiID inputId, int& outValue) {
    if (row < 0 || row >= static_cast<int>(st.filtered.size())) return false;
    int const ti = st.filtered[static_cast<size_t>(row)];
    if (ti < 0 || ti >= static_cast<int>(kEnchantIdCount)) return false;
    outValue = kEnchantIds[ti].id;
    if (!writeBuf(buf, bufSize, std::to_string(outValue))) return false;
    if (ImGuiInputTextState* s = ImGui::GetInputTextState(inputId)) s->ReloadUserBufAndSelectAll();
    ImGuiContext& g = *GImGui;
    if (g.InputTextDeactivatedState.ID == inputId) g.InputTextDeactivatedState.ID = 0;
    st.highlight   = row;
    st.open        = false;
    st.geo.valid   = false;
    st.suppress    = true;
    st.suppressQuery.assign(buf);
    st.ignoreBuf   = false;
    st.initialBuf.assign(buf);
    return true;
}

} // namespace

bool isEnchantIdPath(std::string const& path) {
    // 允许根前缀（如 "root/ench/0/id"、"ench/0/id"、"/ench/0/id"）
    std::vector<std::string> segs;
    size_t                   start = 0;
    while (start <= path.size()) {
        size_t       pos = path.find('/', start);
        std::string  s   = path.substr(start, pos == std::string::npos ? std::string::npos : pos - start);
        if (!s.empty()) segs.push_back(s);
        if (pos == std::string::npos) break;
        start = pos + 1;
    }
    if (segs.size() < 3) return false;
    std::string const& last = segs[segs.size() - 1];
    std::string const& idx  = segs[segs.size() - 2];
    std::string const& list = segs[segs.size() - 3];
    if (last != "id" || !isAllDigits(idx)) return false;
    return list == "ench" || list == "StoredEnchantments" || list == "Enchantments";
}

void preInputKeys(char const* id) {
    if (!id || !id[0]) return;
    ImGuiID const key = ImGui::GetID(id);
    auto          it  = gStates.find(key);
    if (it == gStates.end() || !it->second.open) return;
    // 只在浮层打开时认领：上下键交给列表导航（长按不再移动输入框光标 / 退出编辑）；Tab 交给列表确认；滚轮归列表。
    ImGui::SetKeyOwner(ImGuiKey_UpArrow, key, ImGuiInputFlags_LockThisFrame);
    ImGui::SetKeyOwner(ImGuiKey_DownArrow, key, ImGuiInputFlags_LockThisFrame);
    ImGui::SetKeyOwner(ImGuiKey_Tab, key, ImGuiInputFlags_LockThisFrame);
    ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, key, ImGuiInputFlags_LockThisFrame | ImGuiInputFlags_LockUntilRelease);
}

Result draw(char const* id, char* buf, size_t bufSize, int currentValue) {
    Result res;
    sWheelOverlay = false;
    if (!id || !id[0] || !buf || bufSize == 0) return res;

    ImGuiContext& g  = *GImGui;
    ImGuiIO&      io = g.IO;

    // 1) 先读取输入框状态（LastItemData 仍指向 InputText）
    ImGuiID const inputId  = ImGui::GetItemID();
    bool const    active   = ImGui::IsItemActive();
    bool const    deact    = ImGui::IsItemDeactivated();
    ImVec2 const  inputMin = ImGui::GetItemRectMin();
    ImVec2 const  inputMax = ImGui::GetItemRectMax();
    ImGuiID const stateKey = ImGui::GetID(id);

    State& st = gStates[stateKey];
    if (st.inputId != inputId) {
        st         = State{};
        st.inputId = inputId;
    }
    bool const wasOpen       = st.open;
    bool const wasActivePrev = st.activePrev;
    st.activePrev            = active;

    auto const closeOverlay = [&]() {
        st.open      = false;
        st.geo.valid = false;
    };

    ImVec2 const mouse  = io.MousePos;
    bool const   click  = io.MouseClicked[ImGuiMouseButton_Left];
    // ImGui 1.91 的 InputText 在按下 Enter 的当帧会锁定 Enter 键（SetKeyOwner + LockThisFrame），
    // 使 legacy IsKeyPressed 在该帧返回 false（下一帧才为 true，此时输入框已失焦）。因此这里额外看原始按键状态。
    bool const   enterRaw = io.KeysData[ImGuiKey_Enter - ImGuiKey_NamedKey_BEGIN].Down || io.KeysData[ImGuiKey_KeypadEnter - ImGuiKey_NamedKey_BEGIN].Down;
    bool const   enter  = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || enterRaw;
    bool const   esc    = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || io.KeysData[ImGuiKey_Escape - ImGuiKey_NamedKey_BEGIN].Down;
    // 带 owner 的查询：preInputKeys 已把上下键 / Tab / 滚轮认领给本浮层（owner=stateKey）；
    // 这样长按上下键会在列表里连续切换，而不会被 InputText 当作光标移动 / 退回编辑。
    bool const   tab    = ImGui::IsKeyPressed(ImGuiKey_Tab, ImGuiInputFlags_None, stateKey) && !io.KeyCtrl && !io.KeyAlt;
    bool const   up     = ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, stateKey);
    bool const   down   = ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, stateKey);
    bool const   itemClicked = click && mouse.x >= inputMin.x && mouse.x <= inputMax.x && mouse.y >= inputMin.y && mouse.y <= inputMax.y;

    // 2) 输入框已失焦：处理上一帧仍打开的浮层（点击候选 / Enter）
    if (!active) {
        if (wasOpen) {
            if (click && st.geo.valid && st.geo.rowH > 0.0f) {
                Geo const& geo     = st.geo;
                bool const inListX = mouse.x >= geo.rowLeft && mouse.x <= geo.rowLeft + geo.rowW;
                bool const inListY = mouse.y >= geo.listMin.y && mouse.y <= geo.listMax.y;
                if (inListX && inListY) {
                    int const geoRow = static_cast<int>(std::floor((mouse.y - geo.rowTopY) / geo.rowH));
                    if (geoRow >= 0 && geoRow < static_cast<int>(st.filtered.size())) {
                        int v = 0;
                        if (applyRow(st, geoRow, buf, bufSize, inputId, v)) {
                            res.applied = true;
                            res.value   = v;
                            st.open     = false;
                            return res;
                        }
                    }
                }
            }
            // Enter/Tab 确认；或失焦时若已输入筛选文本（如 sharp / 9），自动采用当前高亮候选（类似浏览器地址栏补全）。
            // 注意：Esc 会恢复原文本，此时 buf == initialBuf，不会误应用；普通点击外部 / 点击「应用修改」也会先套用候选。
            bool const bufChanged = std::string(buf) != st.initialBuf;
            bool const commitOnBlur = deact && bufChanged && !st.filtered.empty();
            if (enter || tab || commitOnBlur) {
                int v = 0;
                if (!st.filtered.empty() && applyRow(st, std::clamp(st.highlight, 0, static_cast<int>(st.filtered.size()) - 1), buf, bufSize, inputId, v)) {
                    res.applied = true;
                    res.value   = v;
                    return res;
                }
            }
            closeOverlay();
            if (enter || tab) {
                // 让 Enter/Tab 只用于本浮层：避免失焦后焦点乱跳
                ImGui::NavMoveRequestCancel();
            }
            return res;
        }
        return res;
    }

    // 3) 输入框激活
    bool const reactivated = !wasActivePrev;
    if (reactivated) {
        st.suppress   = false;
        st.ignoreBuf  = true;
        st.initialBuf = buf;
        st.lastValue  = currentValue;
        st.filterReady = false;
        st.scrollY     = 0.0f;
        st.scrollTarget = 0.0f;
        st.reveal      = true;
        st.open       = true;
        int const cur = rowIndexOfId(currentValue);
        st.highlight  = cur >= 0 ? cur : 0;
        if (ImGuiInputTextState* s = ImGui::GetInputTextState(inputId)) s->SelectAll();
    }
    if (std::string(buf) != st.initialBuf) st.ignoreBuf = false;
    if (currentValue != st.lastValue) {
        st.lastValue = currentValue;
        if (!st.ignoreBuf) {
            int const cur = rowIndexOfId(currentValue);
            if (cur >= 0) st.highlight = cur;
        }
    }

    if (st.suppress) {
        bool const typing = std::string(buf) != st.suppressQuery;
        if (reactivated || typing || itemClicked || up || down) {
            st.suppress = false;
        } else {
            closeOverlay();
            return res;
        }
    }

    ensureFilter(st, buf);
    int const count = static_cast<int>(st.filtered.size());
    if (count > 0) st.highlight = std::clamp(st.highlight, 0, count - 1);
    else st.highlight = 0;

    // 键盘
    bool const overlayWasOpen = wasOpen || reactivated;
    if (overlayWasOpen) {
        if (click && !itemClicked && st.geo.valid && st.geo.rowH > 0.0f) {
            Geo const& geo     = st.geo;
            bool const inListX = mouse.x >= geo.rowLeft && mouse.x <= geo.rowLeft + geo.rowW;
            bool const inListY = mouse.y >= geo.listMin.y && mouse.y <= geo.listMax.y;
            if (inListX && inListY) {
                int const geoRow = static_cast<int>(std::floor((mouse.y - geo.rowTopY) / geo.rowH));
                if (geoRow >= 0 && geoRow < count) {
                    int v = 0;
                    if (applyRow(st, geoRow, buf, bufSize, inputId, v)) {
                        res.applied = true;
                        res.value   = v;
                        return res;
                    }
                }
            }
        }
        if (enter) {
            int v = 0;
            if (count > 0 && applyRow(st, st.highlight, buf, bufSize, inputId, v)) {
                res.applied = true;
                res.value   = v;
                if (!deact) {
                    st.suppress = true;
                    st.suppressQuery.assign(buf);
                }
                return res;
            }
            closeOverlay();
            return res;
        }
        if (tab) {
            int v = 0;
            if (count > 0 && applyRow(st, st.highlight, buf, bufSize, inputId, v)) {
                res.applied = true;
                res.value   = v;
            } else {
                closeOverlay();
            }
            ImGui::NavMoveRequestCancel();
            return res;
        }
        if (up || down) {
            if (count > 0) {
                if (down) st.highlight = (st.highlight + 1) % count;
                if (up) st.highlight = (st.highlight - 1 + count) % count;
                st.reveal = true;
                ImGui::NavMoveRequestCancel();
            }
        }
        if (esc) {
            closeOverlay();
            ImGui::NavMoveRequestCancel();
            return res;
        }
    }

    // 4) 绘制浮层（前景 DrawList，自绘，不创建可聚焦窗口）
    UiTheme&             th    = UiTheme::getInstance();
    ImGuiViewport const* vp    = ImGui::GetMainViewport();
    ImVec2 const         vpPos = vp->Pos;
    ImVec2 const         vpSize = vp->Size;
    float const          fontSz = ImGui::GetFontSize();
    float const          rowH   = std::clamp(fontSz + 10.0f, 26.0f, 32.0f);
    float const          winW   = std::clamp(kWindowW, 260.0f, std::max(260.0f, vpSize.x - 12.0f));
    float const          innerW = std::max(120.0f, winW - kPad * 2.0f);
    int const            visible = std::min(count, kMaxVisible);
    float const          maxListH = std::clamp(vpSize.y * 0.42f, 120.0f, static_cast<float>(kMaxListH));
    float const          listH    = count > 0 ? std::min(static_cast<float>(count) * rowH, maxListH) : rowH;
    float const          maxScroll = std::max(0.0f, static_cast<float>(count) * rowH - listH);
    float const          gutter    = maxScroll > 0.0f ? 8.0f : 0.0f;
    float const          rowW      = std::max(40.0f, innerW - gutter);
    ImVec2 const         hintSize  = ImGui::CalcTextSize(kHint, nullptr, false, innerW);
    float const          spacing   = ImGui::GetStyle().ItemSpacing.y;
    float const          winH      = kPad * 2.0f + listH + spacing + hintSize.y;

    // 滚轮：浮层打开时滚轮归列表（preInputKeys 已认领，弹窗正文/树不会被带着滚）；累积到目标值后缓动。
    if (st.open && io.MouseWheel != 0.0f && maxScroll > 0.0f) {
        st.scrollTarget = std::clamp(st.scrollTarget - io.MouseWheel * rowH * 3.0f, 0.0f, maxScroll);
        st.reveal       = false;
        sWheelOverlay   = true;
    }
    // 键盘导航 / 新打开 / 筛选变化：把高亮行滚入可见区（仅调整目标值，由下方缓动追上）
    if (st.reveal && st.highlight >= 0) {
        float const top = static_cast<float>(st.highlight) * rowH;
        float const bot = top + rowH;
        if (top < st.scrollTarget) st.scrollTarget = top;
        else if (bot > st.scrollTarget + listH) st.scrollTarget = bot - listH;
        st.reveal = false;
    }
    st.scrollTarget = std::clamp(st.scrollTarget, 0.0f, maxScroll);
    // 平滑滚动动画（与其它列表一致：1 - exp(-dt * 16)，关闭平滑滚动时直接到位）
    if (th.animScroll()) {
        float const k = 1.0f - std::exp(-io.DeltaTime * 16.0f);
        float const diff = st.scrollTarget - st.scrollY;
        if (std::fabs(diff) < 0.35f) st.scrollY = st.scrollTarget;
        else st.scrollY += diff * k;
    } else {
        st.scrollY = st.scrollTarget;
    }
    st.scrollY = std::clamp(st.scrollY, 0.0f, maxScroll);

    float x = std::clamp(inputMin.x, vpPos.x + 4.0f, std::max(vpPos.x + 4.0f, vpPos.x + vpSize.x - winW - 4.0f));
    float const belowY = inputMax.y + 2.0f;
    float const aboveY = inputMin.y - winH - 2.0f;
    bool const  placeAbove = (belowY + winH > vpPos.y + vpSize.y - 4.0f) && (aboveY >= vpPos.y + 4.0f);
    float       y = placeAbove ? aboveY : belowY;
    y = std::clamp(y, vpPos.y + 4.0f, std::max(vpPos.y + 4.0f, vpPos.y + vpSize.y - winH - 4.0f));

    ImVec2 const wMin(x, y);
    ImVec2 const wMax(x + winW, y + winH);
    ImVec2 const listMin(x + kPad, y + kPad);
    ImVec2 const listMax(listMin.x + innerW, listMin.y + listH);
    ImVec2 const hintPos(listMin.x, listMax.y + spacing);

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec4      bgCol = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
    ImVec4      borderCol = th.accent();
    borderCol.w = 0.55f;
    dl->AddRectFilled(wMin, wMax, ImGui::ColorConvertFloat4ToU32(bgCol), 6.0f);
    dl->AddRect(wMin, wMax, ImGui::ColorConvertFloat4ToU32(borderCol), 6.0f, 0, 1.0f);
    dl->PushClipRect(wMin, wMax, true);

    bool const winHovered  = mouse.x >= wMin.x && mouse.x <= wMax.x && mouse.y >= wMin.y && mouse.y <= wMax.y;
    bool const mouseInList = mouse.x >= listMin.x && mouse.x <= listMax.x && mouse.y >= listMin.y && mouse.y <= listMax.y;
    if (winHovered || (st.open && io.MouseWheel != 0.0f)) sWheelOverlay = true;

    int hoveredRow = -1;
    if (winHovered && mouseInList && count > 0) {
        float const rowTopY = listMin.y - st.scrollY;
        int const   idx     = static_cast<int>(std::floor((mouse.y - rowTopY) / rowH));
        if (idx >= 0 && idx < count && mouse.x <= listMin.x + rowW) hoveredRow = idx;
    }

    dl->PushClipRect(listMin, listMax, true);
    if (count <= 0) {
        float const ty = listMin.y + (listH - ImGui::GetTextLineHeight()) * 0.5f;
        dl->AddText(ImVec2(listMin.x + 8.0f, ty), ImGui::GetColorU32(th.mutedText()), "无匹配魔咒（可直接输入数字 ID）");
    } else {
        int const first = std::max(0, static_cast<int>(std::floor(st.scrollY / rowH)));
        int const last  = std::min(count - 1, static_cast<int>(std::floor((st.scrollY + listH) / rowH)) + 1);
        for (int i = first; i <= last; ++i) {
            int const ti = st.filtered[static_cast<size_t>(i)];
            if (ti < 0 || ti >= static_cast<int>(kEnchantIdCount)) continue;
            auto const& e = kEnchantIds[ti];
            float const rowTop = listMin.y + static_cast<float>(i) * rowH - st.scrollY;
            if (rowTop + rowH <= listMin.y || rowTop >= listMax.y) continue;

            ImVec2 const rMin(listMin.x + 2.0f, rowTop + 1.0f);
            ImVec2 const rMax(listMin.x + rowW - 2.0f, rowTop + rowH - 1.0f);
            bool const   sel = (i == st.highlight);
            bool const   hov = (i == hoveredRow);
            if (sel) {
                dl->AddRectFilled(rMin, rMax, th.accentU32(hov ? 0.32f : 0.24f), 4.0f);
                dl->AddRect(rMin, rMax, th.accentU32(0.85f), 4.0f, 0, 1.5f);
            } else if (hov) {
                dl->AddRectFilled(rMin, rMax, ImGui::GetColorU32(ImGuiCol_FrameBgHovered, 0.55f), 4.0f);
            }

            std::string idDisp = "#" + std::to_string(e.id);
            float const textY  = rowTop + (rowH - ImGui::GetTextLineHeight()) * 0.5f;
            dl->AddText(ImVec2(listMin.x + 10.0f, textY), sel ? th.accentU32(1.0f) : ImGui::GetColorU32(th.mutedText()), idDisp.c_str());
            dl->AddText(ImVec2(listMin.x + 52.0f, textY), ImGui::GetColorU32(ImGuiCol_Text), e.zh ? e.zh : "");
            std::string key = e.key ? e.key : "";
            float const keyW = ImGui::CalcTextSize(key.c_str()).x;
            float const kx   = listMin.x + rowW - 8.0f - keyW;
            if (kx > listMin.x + 160.0f) {
                dl->AddText(ImVec2(kx, textY), ImGui::GetColorU32(th.mutedText()), key.c_str());
            }
        }
    }
    dl->PopClipRect();

    if (maxScroll > 0.0f && count > 0) {
        float const trackX   = listMin.x + innerW - 6.0f;
        float const trackW   = 4.0f;
        float const trackTop = listMin.y + 2.0f;
        float const trackBot = listMax.y - 2.0f;
        float const trackH   = std::max(8.0f, trackBot - trackTop);
        dl->AddRectFilled(ImVec2(trackX, trackTop), ImVec2(trackX + trackW, trackBot), ImGui::GetColorU32(ImGuiCol_FrameBg, 0.65f), 2.0f);
        float const contentH = static_cast<float>(count) * rowH;
        float const thumbH   = std::max(20.0f, trackH * std::min(1.0f, listH / contentH));
        float const thumbY   = trackTop + (trackH - thumbH) * (st.scrollY / maxScroll);
        dl->AddRectFilled(ImVec2(trackX, thumbY), ImVec2(trackX + trackW, thumbY + thumbH), th.accentU32(0.75f), 2.0f);
    }

    dl->AddText(hintPos, ImGui::GetColorU32(th.mutedText()), kHint);
    dl->PopClipRect();

    st.geo.listMin  = listMin;
    st.geo.listMax  = listMax;
    st.geo.rowTopY  = listMin.y - st.scrollY;
    st.geo.rowLeft  = listMin.x;
    st.geo.rowW     = rowW;
    st.geo.rowH     = rowH;
    st.geo.count    = count;
    st.geo.valid    = true;
    st.open         = true;
    res.open        = true;
    return res;
}

void reset() { gStates.clear(); }

bool overlayConsumesWheel() { return sWheelOverlay; }

} // namespace bedieditor::enchsuggest
