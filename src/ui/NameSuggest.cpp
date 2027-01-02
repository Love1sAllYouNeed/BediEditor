#include "ui/NameSuggest.h"

#include "ui/UiTheme.h"
#include "NameSearch.inc"

#include <imgui.h>
#include <imgui_internal.h> // ReloadUserBufAndSelectAll / NavMoveRequestCancel / InputTextDeactivatedState / BringWindowToDisplayFront

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bedieditor::suggest {

bool sWheelOverlay = false; // 上一帧鼠标是否落在补全浮层上（供 NbtTreeView 抑制下层滚动）
std::atomic<bool> sResetRequest{false}; // 外部 reset() 可能来自输入线程：只置位，渲染线程 draw 开头清空状态

namespace {

using assets::IdEntry;

constexpr int   kMaxResults  = 80;
constexpr float kWindowWidth = 420.0f;
constexpr float kMaxListH    = 260.0f;
constexpr float kPad         = 8.0f;

char const* const kHint = "上下键切换 · Tab 确认 · 鼠标点击选择";
char const* const kEmptyText = "无匹配候选（可直接输入任意 ID）";

// ---------------------------------------------------------------------------
// 字符串辅助
// ---------------------------------------------------------------------------

// 只转换 ASCII 大小写：中文 UTF-8 字节保持不变（按字节比较即可匹配中文名）。
std::string asciiLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string trimCopy(std::string_view s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && static_cast<unsigned char>(s[a]) <= ' ') ++a;
    while (b > a && static_cast<unsigned char>(s[b - 1]) <= ' ') --b;
    return std::string(s.substr(a, b - a));
}

// 按 UTF-8 字符边界截断到 maxW 像素内，末尾加省略号。
std::string ellipsizeToWidth(std::string const& s, float maxW) {
    if (maxW <= 0.0f) return {};
    if (ImGui::CalcTextSize(s.c_str()).x <= maxW) return s;
    std::string out;
    out.reserve(s.size() + 4);
    char const* p   = s.c_str();
    char const* end = p + s.size();
    while (p < end) {
        unsigned char const c = static_cast<unsigned char>(*p);
        size_t              len = 1;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (p + len > end) len = 1;
        std::string cand = out;
        cand.append(p, len);
        cand += "…";
        if (ImGui::CalcTextSize(cand.c_str()).x > maxW) break;
        out.append(p, len);
        p += len;
    }
    if (out.empty()) return "…";
    out += "…";
    return out;
}

// query 是否为 ID 中某个分词前缀（下划线 / 冒号 / 斜杠 / 短横线 / 点之后）。
bool segmentStart(std::string const& s, std::string const& q) {
    if (q.empty() || q.size() > s.size()) return false;
    for (size_t i = 0; i + q.size() <= s.size(); ++i) {
        if (i == 0) continue; // 词首已由前缀判断覆盖
        char const prev = s[i - 1];
        if (prev != '_' && prev != ':' && prev != '/' && prev != '-' && prev != '.') continue;
        if (s.compare(i, q.size(), q) == 0) return true;
    }
    return false;
}

// 归一化「重定向词」：去命名空间、小写、空格/连字符→下划线（与查询归一化一致）
std::string normalizeTerm(std::string s) {
    s = trimCopy(s);
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (s.rfind("minecraft:", 0) == 0) s.erase(0, 10);
    if (!s.empty()) {
        bool ascii = true;
        for (unsigned char c : s) {
            if (c >= 0x80) { ascii = false; break; }
        }
        if (ascii) {
            for (char& c : s) {
                if (c == ' ' || c == '-') c = '_';
            }
        }
    }
    return s;
}

std::unordered_map<std::string, std::pair<std::string, std::string>> const& pinyinByZh() {
    static std::unordered_map<std::string, std::pair<std::string, std::string>> const kMap = [] {
        std::unordered_map<std::string, std::pair<std::string, std::string>> m;
        m.reserve(kNamePinyinCount * 2 + 16);
        for (size_t i = 0; i < kNamePinyinCount; ++i) {
            if (kNamePinyin[i].zh) m.emplace(kNamePinyin[i].zh, std::make_pair(kNamePinyin[i].full ? kNamePinyin[i].full : "", kNamePinyin[i].init ? kNamePinyin[i].init : ""));
        }
        return m;
    }();
    return kMap;
}

std::unordered_map<std::string, std::string> const& redirectTargets() {
    static std::unordered_map<std::string, std::string> const kMap = [] {
        std::unordered_map<std::string, std::string> m;
        m.reserve(kNameRedirectCount * 2 + 16);
        for (size_t i = 0; i < kNameRedirectCount; ++i) {
            if (!kNameRedirects[i].term || !kNameRedirects[i].target) continue;
            std::string term = normalizeTerm(kNameRedirects[i].term);
            if (term.empty()) continue;
            std::string tgt = kNameRedirects[i].target;
            if (tgt.find(':') == std::string::npos) tgt = "minecraft:" + tgt;
            m[term] = tgt;
        }
        return m;
    }();
    return kMap;
}

// ---------------------------------------------------------------------------
// 候选表缓存（小写化 / popular / 中文名回退只做一次；过滤时只做轻量比较）
// ---------------------------------------------------------------------------

struct Row {
    IdEntry const* e           = nullptr;
    bool           blockBacked = false; // 来自方块表（Item 合并表 / Block 表）：图标走 blockIcon
    std::string    id;                  // 表中的完整 ID（显示用）
    std::string    zh;                  // 显示用中文名（表内缺失时已回退 zhName；仍缺失为空）
    std::string    idLower;
    std::string    shortLower;
    std::string    zhLower;
    std::string    pyFull;              // 中文名全拼（小写，去非字母数字；来自 NameSearch.inc）
    std::string    pyInit;              // 中文名拼音首字母
};

struct Table {
    Kind                                      kind    = Kind::Item;
    size_t                                    srcKey  = 0; // 源表规模（检测表内容变化并重建）
    std::vector<IdEntry>                      entries;
    std::vector<Row>                          rows;
    std::unordered_map<std::string, uint32_t> byId;
    std::unordered_map<std::string, uint32_t> redirects; // 归一化词 → 行下标
    std::vector<uint32_t>                     popular;
    uint64_t                                  version = 0;
    bool                                      ready   = false;
};

// 索引：0=Item（Auto 也用它），1=Block，2=Entity
Table    gTables[3];
uint64_t gNextTableVersion = 0;

int kindIndex(Kind k) {
    switch (k) {
    case Kind::Block:  return 1;
    case Kind::Entity: return 2;
    case Kind::Item:
    case Kind::Auto:
    default:           return 0;
    }
}

char const* kindName(Kind k) {
    switch (k) {
    case Kind::Block:  return "block";
    case Kind::Entity: return "entity";
    default:           return "item";
    }
}

// 空输入时优先展示的常用 ID（只作为初始列表排序；仍受表内容约束，缺失则跳过）。
std::vector<char const*> popularSeeds(Kind k) {
    switch (k) {
    case Kind::Block:
        return {
            "stone", "grass_block", "dirt", "cobblestone", "oak_planks", "oak_log", "sand", "gravel",
            "glass", "bricks", "oak_leaves", "short_grass", "tall_grass", "torch", "iron_block",
            "gold_block", "diamond_block", "obsidian", "netherrack", "end_stone", "chest",
            "crafting_table", "furnace", "bedrock", "water", "lava", "tnt", "glowstone",
            "stone_bricks", "deepslate", "emerald_block"
        };
    case Kind::Entity:
        return {
            "zombie", "skeleton", "creeper", "spider", "enderman", "villager", "cow", "pig", "sheep",
            "chicken", "horse", "wolf", "cat", "blaze", "slime", "witch", "phantom", "ravager",
            "piglin", "axolotl", "allay", "warden", "ender_dragon", "wither", "iron_golem"
        };
    case Kind::Item:
    case Kind::Auto:
    default:
        return {
            "diamond", "diamond_sword", "iron_sword", "netherite_sword", "bow", "arrow", "shield",
            "elytra", "apple", "golden_apple", "enchanted_golden_apple", "bread", "cooked_beef",
            "potion", "experience_bottle", "ender_pearl", "iron_ingot", "gold_ingot",
            "diamond_block", "oak_planks", "oak_log", "stone", "dirt", "torch", "iron_pickaxe",
            "diamond_pickaxe", "iron_helmet", "diamond_chestplate", "totem_of_undying",
            "shulker_box", "tnt", "redstone", "compass", "clock", "book", "enchanted_book",
            "name_tag", "saddle", "water_bucket", "lava_bucket", "milk_bucket", "boat", "minecart",
            "firework_rocket", "blaze_rod", "nether_star"
        };
    }
}

Table& ensureTable(Kind kind) {
    Kind const  ck        = (kind == Kind::Auto) ? Kind::Item : kind;
    Table&      t         = gTables[kindIndex(ck)];
    auto const& itemTable = assets::itemIds();
    auto const& blockTable = assets::blockIds();
    auto const& entityTable = assets::entityIds();
    size_t const expectedSize = (ck == Kind::Item) ? (itemTable.size() + blockTable.size())
                              : (ck == Kind::Block) ? blockTable.size()
                                                    : entityTable.size();
    if (t.ready && t.srcKey == expectedSize) return t;

    t         = Table{};
    t.kind    = ck;
    t.srcKey  = expectedSize;
    t.version = ++gNextTableVersion;

    // Item / Auto：物品表 + 方块表合并去重（方块条目带 blockBacked 标记，图标走 blockIcon）。
    // 物品栏中的方块物品（stone / oak_planks / torch 等）不属于 zh_CN.lang 的 item.* 表，必须合并方块表才搜得到。
    struct Unit {
        IdEntry const* e = nullptr;
        bool           blockBacked = false;
    };
    std::vector<Unit> units;
    if (ck == Kind::Item) {
        std::unordered_set<std::string> seen;
        seen.reserve(itemTable.size() + blockTable.size());
        units.reserve(itemTable.size() + blockTable.size());
        for (auto const& e : itemTable) {
            seen.insert(e.id);
            units.push_back({&e, false});
        }
        for (auto const& e : blockTable) {
            if (seen.insert(e.id).second) units.push_back({&e, true});
        }
    } else if (ck == Kind::Block) {
        units.reserve(blockTable.size());
        for (auto const& e : blockTable) units.push_back({&e, true});
    } else {
        units.reserve(entityTable.size());
        for (auto const& e : entityTable) units.push_back({&e, false});
    }

    t.entries.reserve(units.size());
    for (auto const& u : units) t.entries.push_back(*u.e);
    t.rows.reserve(units.size());
    for (size_t i = 0; i < units.size(); ++i) {
        IdEntry const& e = t.entries[i];
        Row            r;
        r.e           = &e;
        r.blockBacked = units[i].blockBacked;
        r.id          = e.id;
        r.zh          = e.zh;
        r.idLower     = asciiLower(e.id);
        r.shortLower  = asciiLower(assets::shortId(e.id));
        if (r.zh.empty()) {
            // 表内缺失中文名：回退 GameAssets 查询（游戏当前语言）；仍无则留空。
            std::string z = assets::zhName(e.id, r.blockBacked ? "block" : kindName(ck));
            if (z != e.id && z != assets::normalizeId(e.id)) r.zh = z;
        }
        r.zhLower = asciiLower(r.zh);
        if (auto pit = pinyinByZh().find(r.zh); pit != pinyinByZh().end()) {
            r.pyFull = pit->second.first;
            r.pyInit = pit->second.second;
        }
        t.rows.push_back(std::move(r));
    }
    for (uint32_t i = 0; i < static_cast<uint32_t>(t.rows.size()); ++i) {
        t.byId.emplace(t.rows[i].id, i);
    }
    // 重定向词 → 行：旧 ID / 旧中文名 / 常用简称 / 全部中文名精确重定向
    for (auto const& [term, tgt] : redirectTargets()) {
        auto it = t.byId.find(tgt);
        if (it != t.byId.end()) t.redirects.emplace(term, it->second);
    }
    // popular 列表
    {
        std::vector<uint8_t> used(t.rows.size(), 0);
        for (char const* seed : popularSeeds(ck)) {
            std::string full = std::string("minecraft:") + seed;
            auto        it   = t.byId.find(full);
            if (it == t.byId.end()) it = t.byId.find(std::string(seed));
            if (it != t.byId.end() && it->second < used.size() && !used[it->second]) {
                used[it->second] = 1;
                t.popular.push_back(it->second);
            }
        }
    }
    t.ready = true;
    return t;
}

std::vector<uint32_t> filterRows(Table const& t, std::string const& raw) {
    std::vector<uint32_t> out;
    std::string           q  = asciiLower(trimCopy(raw));
    std::string           idQ = q;
    if (idQ.rfind("minecraft:", 0) == 0) idQ.erase(0, 10);
    for (char& c : idQ) {
        if (c == ' ' || c == '-') c = '_';
    }

    // 空查询（含只有 "minecraft:" 的情况）：popular 优先，其后按表顺序补齐。
    if (q.empty() || idQ.empty()) {
        out.reserve(static_cast<size_t>(kMaxResults));
        std::vector<uint8_t> seen(t.rows.size(), 0);
        for (uint32_t idx : t.popular) {
            if (idx < seen.size() && !seen[idx]) {
                seen[idx] = 1;
                out.push_back(idx);
                if (static_cast<int>(out.size()) >= kMaxResults) break;
            }
        }
        for (uint32_t idx = 0; idx < static_cast<uint32_t>(t.rows.size()) && static_cast<int>(out.size()) < kMaxResults; ++idx) {
            if (!seen[idx]) out.push_back(idx);
        }
        return out;
    }

    // 拼音查询：只由字母组成（支持首字母 / 全拼；不匹配中文名子串——中文输入法在游戏内不可用）。
    std::string pyQ;
    bool        pyEligible = true;
    for (char c : idQ) {
        if (c >= 'a' && c <= 'z') pyQ.push_back(c);
        else { pyEligible = false; break; }
    }
    if (!pyEligible) pyQ.clear();

    // 重定向命中：旧 ID / 旧中文名 / 简称（如 grass→grass_block、tallgrass→short_grass、shitou→stone）
    auto const& rmap = redirectTargets();
    uint32_t    redirectIdx = UINT32_MAX;
    if (auto it = rmap.find(normalizeTerm(q)); it != rmap.end()) {
        auto rit = t.byId.find(it->second);
        if (rit != t.byId.end()) redirectIdx = rit->second;
    }
    if (redirectIdx == UINT32_MAX && idQ != q) {
        if (auto it = rmap.find(idQ); it != rmap.end()) {
            auto rit = t.byId.find(it->second);
            if (rit != t.byId.end()) redirectIdx = rit->second;
        }
    }

    struct Hit {
        uint32_t idx;
        int      rank;
    };
    std::vector<Hit> hits;
    hits.reserve(256);
    std::vector<uint8_t> seen(t.rows.size(), 0);
    auto pushHit = [&](uint32_t idx, int rank) {
        if (idx >= seen.size() || seen[idx]) return;
        seen[idx] = 1;
        hits.push_back({idx, rank});
    };
    if (redirectIdx != UINT32_MAX) pushHit(redirectIdx, 0);

    for (uint32_t i = 0; i < static_cast<uint32_t>(t.rows.size()); ++i) {
        if (i == redirectIdx) continue;
        Row const& r = t.rows[i];
        int        rank = -1;
        bool const exact     = r.shortLower == idQ || r.idLower == ("minecraft:" + idQ) || r.idLower == idQ;
        bool const idPrefix  = r.shortLower.rfind(idQ, 0) == 0 || r.idLower.rfind(idQ, 0) == 0;
        bool const pyPrefix  = !pyQ.empty() && ((r.pyInit.rfind(pyQ, 0) == 0) || (r.pyFull.rfind(pyQ, 0) == 0));
        if (exact) {
            rank = 0;
        } else if (idPrefix || pyPrefix) {
            rank = 1;
        } else if (segmentStart(r.shortLower, idQ) || segmentStart(r.idLower, idQ)) {
            rank = 2;
        } else {
            bool const idSub = r.idLower.find(idQ) != std::string::npos;
            bool const pySub = pyQ.size() >= 2 && r.pyFull.find(pyQ) != std::string::npos;
            if (idSub || pySub) rank = 3;
        }
        if (rank >= 0) pushHit(i, rank);
    }
    std::stable_sort(hits.begin(), hits.end(), [](Hit const& a, Hit const& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        return a.idx < b.idx;
    });
    if (hits.size() > static_cast<size_t>(kMaxResults)) hits.resize(kMaxResults);
    out.reserve(hits.size());
    for (auto const& h : hits) out.push_back(h.idx);
    return out;
}

// ---------------------------------------------------------------------------
// 每个输入框的状态
// ---------------------------------------------------------------------------

struct Geo {
    ImVec2 listMin{};
    ImVec2 listMax{};
    float  rowTopY = 0.0f; // 第 0 行顶部屏幕 Y（已含上一帧 scrollY）
    float  rowLeft = 0.0f;
    float  rowW    = 0.0f;
    float  rowH    = 0.0f;
    int    count   = 0;
};

struct State {
    ImGuiID inputId     = 0;
    bool    open        = false;
    bool    activePrev  = false;  // 上一帧输入框是否激活（检测重新激活）
    bool    suppress    = false;  // Tab 应用后：输入框仍聚焦但先不弹列表，直到文本变化 / 重新点击 / ↑↓
    std::string suppressQuery;
    std::string originBuf;        // 激活时的初始文本（用于失焦自动套用候选；Esc 恢复原文本时不误套用）
    int     highlight   = 0;
    int     scrollTo    = -1;     // 待“滚动到可见”的行号；-1 表示无
    float   scrollY     = 0.0f;   // 动画显示中的滚动位置
    float   scrollTarget = 0.0f;  // 目标滚动位置（滚轮 / 键盘导航）
    std::string query;
    Kind    filterKind  = Kind::Auto;
    bool    filteredReady = false;
    uint64_t tableVersion = 0;
    std::vector<uint32_t> filtered;
    bool    geoValid    = false;
    Geo     geo;
};

std::unordered_map<ImGuiID, State> gStates;

void ensureFilter(State& st, char const* buf, Kind kind) {
    Kind const  ck  = (kind == Kind::Auto) ? Kind::Item : kind;
    Table&      t   = ensureTable(ck);
    std::string cur = buf ? std::string(buf) : std::string();
    if (st.filteredReady && st.query == cur && st.filterKind == ck && st.tableVersion == t.version) return;
    st.filtered     = filterRows(t, cur);
    st.query        = std::move(cur);
    st.filterKind   = ck;
    st.tableVersion = t.version;
    st.filteredReady = true;
    st.highlight    = 0;
    st.scrollTo     = 0;
    st.scrollTarget = 0.0f;
}

bool writeBuf(char* buf, size_t bufSize, std::string const& id) {
    if (!buf || bufSize == 0 || id.size() + 1 > bufSize) return false;
    std::memcpy(buf, id.c_str(), id.size() + 1);
    return true;
}

// 把候选写入 buf，并处理 ImGui InputText 的内部文本 / 失焦回写状态。
//   - 输入框仍激活（Tab）：ReloadUserBufAndSelectAll 让下一帧显示新 ID 并全选，便于继续输入。
//   - 输入框已失焦（Enter / 鼠标点击）：清掉 InputTextDeactivatedState.ID，避免下一帧 InputText
//     把失焦前的旧文本重新写回 buf 覆盖候选。
bool applyCandidate(State& st, Table const& t, int row, char* buf, size_t bufSize, ImGuiID inputId) {
    if (row < 0 || row >= static_cast<int>(st.filtered.size())) return false;
    uint32_t const ti = st.filtered[static_cast<size_t>(row)];
    if (ti >= t.rows.size() || !t.rows[ti].e) return false;
    if (!writeBuf(buf, bufSize, t.rows[ti].e->id)) return false;
    if (ImGuiInputTextState* s = ImGui::GetInputTextState(inputId)) s->ReloadUserBufAndSelectAll();
    ImGuiContext& g = *GImGui;
    if (g.InputTextDeactivatedState.ID == inputId) g.InputTextDeactivatedState.ID = 0;
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// 公开 API
// ---------------------------------------------------------------------------

std::vector<assets::IdEntry> const& candidates(Kind kind) {
    if (kind == Kind::Block) return assets::blockIds();
    if (kind == Kind::Entity) return assets::entityIds();
    return ensureTable(Kind::Item).entries; // Item / Auto：物品表 + 方块表合并去重
}

void reset() {
    // 线程安全：只置请求位；状态清空在渲染线程的 draw() 开头完成。
    sResetRequest.store(true, std::memory_order_release);
}

void preInputKeys(char const* id) {
    if (!id || !id[0]) return;
    ImGuiID const key = ImGui::GetID(id);
    auto          it  = gStates.find(key);
    if (it == gStates.end() || !it->second.open) return;
    // 浮层打开时把上下键 / Tab / 滚轮认领给本浮层：长按上下键只移动候选高亮，绝不会被 InputText 当作光标移动或失焦。
    ImGui::SetKeyOwner(ImGuiKey_UpArrow, key, ImGuiInputFlags_LockThisFrame);
    ImGui::SetKeyOwner(ImGuiKey_DownArrow, key, ImGuiInputFlags_LockThisFrame);
    ImGui::SetKeyOwner(ImGuiKey_Tab, key, ImGuiInputFlags_LockThisFrame);
    ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, key, ImGuiInputFlags_LockThisFrame | ImGuiInputFlags_LockUntilRelease);
}

Result draw(char const* id, char* buf, size_t bufSize, Kind kind) {
    Result res;
    if (sResetRequest.exchange(false, std::memory_order_acq_rel)) gStates.clear();
    sWheelOverlay = false; // 本帧重新计算；NbtTreeView 在本函数调用前读取上一帧值
    if (!id || !id[0] || !buf || bufSize == 0) return res;

    ImGuiContext& g  = *GImGui;
    ImGuiIO&      io = g.IO;

    // ---- 1) 必须在绘制本函数任何窗口/控件之前读取输入框状态（LastItemData 指向 InputText） ----
    ImGuiID const inputId  = ImGui::GetItemID();
    bool const    active   = ImGui::IsItemActive();
    bool const    deact    = ImGui::IsItemDeactivated();
    ImVec2 const  inputMin = ImGui::GetItemRectMin();
    ImVec2 const  inputMax = ImGui::GetItemRectMax();
    ImGuiID const stateKey = ImGui::GetID(id);

    State& st = gStates[stateKey];
    if (st.inputId != inputId) {
        st       = State{};
        st.inputId = inputId;
    }
    bool const wasOpen       = st.open;
    bool const wasActivePrev = st.activePrev;
    st.activePrev            = active;

    auto const closeOverlay = [&]() {
        st.open      = false;
        st.geoValid  = false;
        st.scrollTo  = -1;
        st.suppress  = false;
    };
    auto const closeAfterApply = [&]() {
        st.open      = false;
        st.geoValid  = false;
        st.scrollTo  = -1;
        st.suppress  = true;
        st.suppressQuery.assign(buf);
    };

    ImVec2 const  mouse = io.MousePos;
    bool const    click = io.MouseClicked[ImGuiMouseButton_Left];
    // InputText 在按下 Enter 的当帧会锁定 Enter（SetKeyOwner + LockThisFrame），legacy IsKeyPressed 当帧为 false；
    // 额外读取原始按键状态，保证候选能当帧应用（与 EnchantSuggest 一致）。
    bool const    enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)
                        || io.KeysData[ImGuiKey_Enter - ImGuiKey_NamedKey_BEGIN].Down || io.KeysData[ImGuiKey_KeypadEnter - ImGuiKey_NamedKey_BEGIN].Down;
    bool const    esc   = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || io.KeysData[ImGuiKey_Escape - ImGuiKey_NamedKey_BEGIN].Down;
    // 带 owner 的查询：preInputKeys 已把上下键 / Tab / 滚轮认领给本浮层（owner=stateKey）；
    // 长按上下键会连续切换候选，输入框保持激活。
    bool const    tab   = ImGui::IsKeyPressed(ImGuiKey_Tab, ImGuiInputFlags_None, stateKey) && !io.KeyCtrl && !io.KeyAlt;
    bool const    up    = ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, stateKey);
    bool const    down  = ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, stateKey);

    // ---- 2) 输入框已失焦：先处理上一帧仍打开的浮层（Enter / 鼠标点击 / 失焦） ----
    if (!active) {
        if (wasOpen) {
            // 鼠标点击落在上一帧的候选行上：InputText 已因“点击外部”失焦，这里按上一帧几何定位行并应用。
            if (click && st.geoValid && st.geo.rowH > 0.0f) {
                Geo const& geo = st.geo;
                bool const inListX = mouse.x >= geo.rowLeft && mouse.x <= geo.rowLeft + geo.rowW;
                bool const inListY = mouse.y >= geo.listMin.y && mouse.y <= geo.listMax.y;
                if (inListX && inListY) {
                    int const geoRow = static_cast<int>(std::floor((mouse.y - geo.rowTopY) / geo.rowH));
                    if (geoRow >= 0 && geoRow < geo.count && geoRow < static_cast<int>(st.filtered.size())) {
                        Table const& t       = ensureTable(st.filterKind);
                        bool const   applied = applyCandidate(st, t, geoRow, buf, bufSize, inputId);
                        if (applied) {
                            closeAfterApply();
                            res.applied = true;
                        } else {
                            closeOverlay();
                        }
                        return res;
                    }
                }
            }
            // Enter 让 InputText 失焦：应用高亮候选（若之前有列表），否则仅收起（提交输入框文本）。
            if (enter) {
                ensureFilter(st, buf, kind);
                bool applied = false;
                if (!st.filtered.empty()) {
                    int const     row = std::clamp(st.highlight, 0, static_cast<int>(st.filtered.size()) - 1);
                    Table const&  t   = ensureTable(st.filterKind);
                    applied           = applyCandidate(st, t, row, buf, bufSize, inputId);
                }
                if (applied) {
                    closeAfterApply();
                    res.applied = true;
                } else {
                    closeOverlay();
                }
                return res;
            }
            // 失焦自动套用：输入了筛选文本（与激活时不同）且仍有候选时，点击别处 / 点击「应用修改」等会先采用当前高亮候选。
            // 这样在添加物品框输入 cfk 后直接点「添加到槽位」也会加入 grass_block，而不是字面量 cfk。
            // Esc 会恢复原文本（buf == originBuf），不会误套用。
            if (deact && !st.filtered.empty() && std::string(buf) != st.originBuf) {
                ensureFilter(st, buf, kind);
                if (!st.filtered.empty()) {
                    Table const& t       = ensureTable(st.filterKind);
                    int const     row    = std::clamp(st.highlight, 0, static_cast<int>(st.filtered.size()) - 1);
                    if (applyCandidate(st, t, row, buf, bufSize, inputId)) {
                        closeAfterApply();
                        res.applied = true;
                        return res;
                    }
                }
            }
            // 点别处 / Esc / 程序性失焦：关闭，不应用。
            (void)esc;
            closeOverlay();
            return res;
        }
        return res;
    }

    // ---- 3) 输入框仍激活 ----
    // 先按当前 buf 更新过滤（文本或类型变化时重置高亮 / 滚动）。
    ensureFilter(st, buf, kind);

    bool const itemClicked = click && mouse.x >= inputMin.x && mouse.x <= inputMax.x && mouse.y >= inputMin.y && mouse.y <= inputMax.y;
    bool const reactivated = !wasActivePrev;
    if (reactivated) st.originBuf.assign(buf);

    // Tab 应用后保持关闭，直到：继续编辑 / 再次点击输入框 / 重新激活输入框 / 按 ↑↓。
    if (st.suppress) {
        std::string const cur = buf;
        bool const        typing = cur != st.suppressQuery;
        if (reactivated || typing || itemClicked || up || down) {
            st.suppress = false;
        } else {
            st.open     = false;
            st.geoValid = false;
            st.scrollTo = -1;
            return res;
        }
    }

    bool const overlayWasOpen = wasOpen;

    if (overlayWasOpen) {
        // 鼠标点击候选行：前景 DrawList 不创建 ImGui item，InputText 可能仍保持激活；这里按上一帧几何命中并应用。
        if (click && !itemClicked && st.geoValid && st.geo.rowH > 0.0f) {
            Geo const& geo = st.geo;
            bool const inListX = mouse.x >= geo.rowLeft && mouse.x <= geo.rowLeft + geo.rowW;
            bool const inListY = mouse.y >= geo.listMin.y && mouse.y <= geo.listMax.y;
            if (inListX && inListY) {
                int const geoRow = static_cast<int>(std::floor((mouse.y - geo.rowTopY) / geo.rowH));
                if (geoRow >= 0 && geoRow < geo.count && geoRow < static_cast<int>(st.filtered.size())) {
                    Table const& t = ensureTable(st.filterKind);
                    if (applyCandidate(st, t, geoRow, buf, bufSize, inputId)) {
                        closeAfterApply();
                        res.applied = true;
                    } else {
                        closeOverlay();
                    }
                    return res;
                }
            }
        }
        if (enter) {
            // 仅在输入框 Enter 后仍保持激活（如用户自行处理）时走到这里；与失焦分支一致：应用高亮候选。
            bool applied = false;
            if (!st.filtered.empty()) {
                int const     row = std::clamp(st.highlight, 0, static_cast<int>(st.filtered.size()) - 1);
                Table const&  t   = ensureTable(st.filterKind);
                applied           = applyCandidate(st, t, row, buf, bufSize, inputId);
            }
            if (applied) {
                closeAfterApply();
                res.applied = true;
            } else {
                closeOverlay();
            }
            return res;
        }
        if (tab) {
            bool applied = false;
            if (!st.filtered.empty()) {
                int const     row = std::clamp(st.highlight, 0, static_cast<int>(st.filtered.size()) - 1);
                Table const&  t   = ensureTable(st.filterKind);
                applied           = applyCandidate(st, t, row, buf, bufSize, inputId);
            }
            // 取消 ImGui 的 Tab 导航请求：焦点留在输入框，不跳到下一个控件。
            ImGui::NavMoveRequestCancel();
            if (applied) {
                closeAfterApply();
                res.applied = true;
            } else {
                // 没有候选：收起列表但保留输入文本；同样抑制 Tab 切换焦点并避免下一帧立即重开。
                closeAfterApply();
            }
            return res;
        }
        if (up || down) {
            int const n = static_cast<int>(st.filtered.size());
            if (n > 0) {
                if (down) st.highlight = (st.highlight + 1) % n;
                if (up) st.highlight = (st.highlight - 1 + n) % n;
                st.scrollTo = st.highlight;
            }
            // 取消 ↑/↓ 的导航请求：不让 ImGui 把键盘焦点移到其它控件（输入框单行不消费 ↑↓）。
            ImGui::NavMoveRequestCancel();
        }
    } else {
        // 新打开 / 重新打开：高亮第一项并回到列表顶部。
        st.highlight    = 0;
        st.scrollTo     = 0;
        st.scrollY      = 0.0f;
        st.scrollTarget = 0.0f;
        if (up || down) ImGui::NavMoveRequestCancel();
    }

    // ---- 4) 绘制浮层（前景 DrawList 自绘：一定盖在弹窗/所有窗口之上，且不创建可聚焦窗口）----
    UiTheme&             th = UiTheme::getInstance();
    ImGuiViewport const* vp = ImGui::GetMainViewport();
    ImVec2 const         vpPos  = vp->Pos;
    ImVec2 const         vpSize = vp->Size;

    float const fontSz = ImGui::GetFontSize();
    float const rowH   = std::clamp(fontSz + 10.0f, 26.0f, 32.0f);
    float const iconSz = std::clamp(rowH - 6.0f, 18.0f, 24.0f);
    float const winW   = std::clamp(kWindowWidth, 260.0f, std::max(260.0f, vpSize.x - 12.0f));
    float const innerW = std::max(120.0f, winW - kPad * 2.0f);

    int const   count    = static_cast<int>(st.filtered.size());
    float const maxListH = std::clamp(vpSize.y * 0.42f, 120.0f, kMaxListH);
    float const listH    = count > 0 ? std::min(static_cast<float>(count) * rowH, maxListH) : rowH;
    float const maxScroll = std::max(0.0f, static_cast<float>(count) * rowH - listH);
    float const gutter    = maxScroll > 0.0f ? 8.0f : 0.0f;
    float const rowW      = std::max(40.0f, innerW - gutter);
    ImVec2 const hintSize = ImGui::CalcTextSize(kHint, nullptr, false, innerW);
    float const  spacing  = ImGui::GetStyle().ItemSpacing.y;
    float const  winH     = kPad * 2.0f + listH + spacing + hintSize.y;

    // 滚轮：浮层打开时滚轮归候选列表（preInputKeys 已认领滚轮，弹窗正文 / 下方的 NBT 树不会被带走滚动）。
    if (st.open && io.MouseWheel != 0.0f && maxScroll > 0.0f) {
        st.scrollTarget = std::clamp(st.scrollTarget - io.MouseWheel * rowH * 3.0f, 0.0f, maxScroll);
        st.scrollTo     = -1;
        sWheelOverlay   = true;
    }
    // 键盘导航 / 新打开 / 筛选变化：把高亮行滚入可见区（只改目标，由缓动追上）
    if (st.scrollTo >= 0) {
        float const top = static_cast<float>(st.scrollTo) * rowH;
        float const bot = top + rowH;
        if (top < st.scrollTarget) st.scrollTarget = top;
        else if (bot > st.scrollTarget + listH) st.scrollTarget = bot - listH;
        st.scrollTo = -1;
    }
    st.scrollTarget = std::clamp(st.scrollTarget, 0.0f, maxScroll);
    // 平滑滚动动画（1 - exp(-dt * 16)；关闭「界面平滑滚动」时直接到位）
    if (th.animScroll()) {
        float const k    = 1.0f - std::exp(-io.DeltaTime * 16.0f);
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
    // 弹窗/窗体背景 + 边框
    ImVec4       bgCol = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
    ImVec4       borderCol = th.accent();
    borderCol.w = 0.55f;
    dl->AddRectFilled(wMin, wMax, ImGui::ColorConvertFloat4ToU32(bgCol), 6.0f);
    dl->AddRect(wMin, wMax, ImGui::ColorConvertFloat4ToU32(borderCol), 6.0f, 0, 1.0f);
    dl->PushClipRect(wMin, wMax, true);

    bool const winHovered  = mouse.x >= wMin.x && mouse.x <= wMax.x && mouse.y >= wMin.y && mouse.y <= wMax.y;
    bool const mouseInList = mouse.x >= listMin.x && mouse.x <= listMax.x && mouse.y >= listMin.y && mouse.y <= listMax.y;
    if (winHovered || (st.open && io.MouseWheel != 0.0f)) sWheelOverlay = true; // 供 NbtTreeView 等抑制下层滚动（下一帧生效）

    int hoveredRow = -1;
    if (winHovered && mouseInList && count > 0 && st.scrollY >= 0.0f) {
        float const rowTopY = listMin.y - st.scrollY;
        int const   idx     = static_cast<int>(std::floor((mouse.y - rowTopY) / rowH));
        if (idx >= 0 && idx < count && mouse.x <= listMin.x + rowW) hoveredRow = idx;
    }

    Table const& tbl = ensureTable(st.filterKind);

    // 候选行（自绘，不创建 ImGui item，不抢输入框焦点）
    dl->PushClipRect(listMin, listMax, true);
    if (count <= 0) {
        float const ty = listMin.y + (listH - ImGui::GetTextLineHeight()) * 0.5f;
        dl->AddText(ImVec2(listMin.x + 8.0f, ty), ImGui::GetColorU32(th.mutedText()), kEmptyText);
    } else {
        int const first = std::max(0, static_cast<int>(std::floor(st.scrollY / rowH)));
        int const last  = std::min(count - 1, static_cast<int>(std::floor((st.scrollY + listH) / rowH)) + 1);
        for (int i = first; i <= last; ++i) {
            uint32_t const ti = st.filtered[static_cast<size_t>(i)];
            if (ti >= tbl.rows.size()) continue;
            Row const&   r   = tbl.rows[ti];
            IdEntry const* e = r.e;
            if (!e) continue;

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

            // 图标（item / block / entity；0 由 drawIcon 画占位）
            ImTextureID tex = 0;
            switch (st.filterKind) {
            case Kind::Block:  tex = assets::blockIcon(e->id); break;
            case Kind::Entity: tex = assets::entityIcon(e->id, false); break;
            default:           tex = r.blockBacked ? assets::blockIcon(e->id) : assets::itemIcon(e->id); break;
            }
            float const iy = rowTop + (rowH - iconSz) * 0.5f;
            ImVec2 const iMin(listMin.x + 6.0f, iy);
            ImVec2 const iMax(iMin.x + iconSz, iMin.y + iconSz);
            assets::drawIcon(dl, tex, iMin, iMax, 3.0f, ImGui::GetColorU32(ImGuiCol_FrameBg), true);

            // 文本：左侧完整 ID（过长省略），右侧中文名（放不下则隐藏）
            float const textX    = iMax.x + 8.0f;
            float const rightEdge = listMin.x + rowW - 6.0f;
            float const avail    = std::max(20.0f, rightEdge - textX);
            bool const  hasZh    = !r.zh.empty();
            float const zhW      = hasZh ? ImGui::CalcTextSize(r.zh.c_str()).x : 0.0f;
            bool const  showZh   = hasZh && zhW + 12.0f <= avail;
            float const idMaxW   = std::max(20.0f, avail - (showZh ? zhW + 12.0f : 0.0f));
            std::string idDisp   = r.id;
            if (ImGui::CalcTextSize(idDisp.c_str()).x > idMaxW) idDisp = ellipsizeToWidth(r.id, idMaxW);
            float const textY    = rowTop + (rowH - ImGui::GetTextLineHeight()) * 0.5f;
            ImU32 const idCol    = ImGui::GetColorU32(ImGuiCol_Text);
            dl->AddText(ImVec2(textX, textY), idCol, idDisp.c_str());
            if (showZh) {
                float const zx = rightEdge - zhW;
                ImU32 const zc = sel ? th.accentU32(1.0f) : ImGui::GetColorU32(th.mutedText());
                dl->AddText(ImVec2(zx, textY), zc, r.zh.c_str());
            }
        }
    }
    dl->PopClipRect();

    // 自定义细滚动条（仅当列表可滚动时）
    if (maxScroll > 0.0f && count > 0) {
        float const trackX = listMin.x + innerW - 6.0f;
        float const trackW = 4.0f;
        float const trackTop = listMin.y + 2.0f;
        float const trackBot = listMax.y - 2.0f;
        float const trackH   = std::max(8.0f, trackBot - trackTop);
        dl->AddRectFilled(ImVec2(trackX, trackTop), ImVec2(trackX + trackW, trackBot), ImGui::GetColorU32(ImGuiCol_FrameBg, 0.65f), 2.0f);
        float const contentH = static_cast<float>(count) * rowH;
        float const thumbH   = std::max(20.0f, trackH * std::min(1.0f, listH / contentH));
        float const thumbY   = trackTop + (trackH - thumbH) * (st.scrollY / maxScroll);
        dl->AddRectFilled(ImVec2(trackX, thumbY), ImVec2(trackX + trackW, thumbY + thumbH), th.accentU32(0.75f), 2.0f);
    }

    // 底部操作提示
    dl->AddText(hintPos, ImGui::GetColorU32(th.mutedText()), kHint);
    dl->PopClipRect();

    Geo geo{};
    geo.listMin  = listMin;
    geo.listMax  = listMax;
    geo.rowTopY  = listMin.y - st.scrollY;
    geo.rowLeft  = listMin.x;
    geo.rowW     = rowW;
    geo.rowH     = rowH;
    geo.count    = count;
    st.geo       = geo;
    st.geoValid  = true;
    st.open      = true;
    res.open     = true;
    return res;
}

bool overlayConsumesWheel() { return sWheelOverlay; }

} // namespace bedieditor::suggest
