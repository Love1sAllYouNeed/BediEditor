#include "ui/NbtTreeView.h"
#include "ui/InventoryEditor.h"
#include "ui/EnchantSuggest.h"
#include "ui/NameSuggest.h"
#include "ui/UiLayout.h"

#include "diag/Log.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"

#include <ll/api/mod/NativeMod.h>

#include <imgui.h>
#include <imgui_internal.h> // ImGuiInputTextState（激活中数值框的文本重载）/ 滚轮键归属（SetKeyOwner）
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <climits>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

namespace bedieditor {

namespace {

// 是否存在“位于当前绘制层级之上”的弹窗：普通 NBT 页里自身右键菜单/模态算；嵌入物品栏模态内的 tag 树
// （BeginPopupStack 已含外层模态）只把模态之上的嵌套弹窗算作打开，避免模态本身被误判而禁用右键/滚轮。
bool hasPopupAboveCurrentBegin() {
    ImGuiContext& g = *GImGui;
    return g.OpenPopupStack.Size > g.BeginPopupStack.Size;
}



std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

char const* tagTypeName(Tag::Type type) {
    switch (type) {
    case Tag::End:       return "End";
    case Tag::Byte:      return "Byte";
    case Tag::Short:     return "Short";
    case Tag::Int:       return "Int";
    case Tag::Int64:     return "Int64";
    case Tag::Float:     return "Float";
    case Tag::Double:    return "Double";
    case Tag::ByteArray: return "ByteArray";
    case Tag::String:    return "String";
    case Tag::List:      return "List";
    case Tag::Compound:  return "Compound";
    case Tag::IntArray:  return "IntArray";
    default:             return "?";
    }
}

std::string trimCopy(std::string const& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && static_cast<unsigned char>(s[a]) <= ' ') ++a;
    while (b > a && static_cast<unsigned char>(s[b - 1]) <= ' ') --b;
    return s.substr(a, b - a);
}

// 按 UTF-8 字符边界截断，避免把多字节字符劈成乱码
std::string utf8Truncate(std::string const& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t n = maxBytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n) + "…";
}

bool isAllDigits(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

bool parseU64(std::string_view s, unsigned long long& out) {
    if (!isAllDigits(s)) return false;
    unsigned long long v = 0;
    for (char c : s) {
        if (v > 900000000000000000ULL) return false;
        v = v * 10ULL + static_cast<unsigned long long>(c - '0');
    }
    out = v;
    return true;
}

// 路径深度：根下第一级为 1
int pathDepth(std::string const& p) {
    if (p.empty()) return 0;
    return 1 + static_cast<int>(std::count(p.begin(), p.end(), '/'));
}

// 树形自然顺序：列表下标按数值比较（Items/2 在 Items/10 之前），其余按字典序
bool naturalPathLess(std::string_view a, std::string_view b) {
    size_t ia = 0;
    size_t ib = 0;
    while (ia < a.size() && ib < b.size()) {
        size_t ea = a.find('/', ia);
        if (ea == std::string_view::npos) ea = a.size();
        size_t eb = b.find('/', ib);
        if (eb == std::string_view::npos) eb = b.size();

        std::string_view sa = a.substr(ia, ea - ia);
        std::string_view sb = b.substr(ib, eb - ib);

        unsigned long long va = 0;
        unsigned long long vb = 0;
        int                cmp = 0;
        if (parseU64(sa, va) && parseU64(sb, vb)) {
            if (va != vb) {
                cmp = (va < vb) ? -1 : 1;
            } else {
                cmp = sa.compare(sb);
            }
        } else {
            cmp = sa.compare(sb);
        }
        if (cmp != 0) return cmp < 0;

        bool const enda = (ea == a.size());
        bool const endb = (eb == b.size());
        if (enda || endb) return enda && !endb;
        ia = ea + 1;
        ib = eb + 1;
    }
    return a.size() < b.size();
}

bool nextSegment(std::string_view path, std::string& seg, std::string_view& rest) {
    if (path.empty()) return false;
    size_t const p = path.find('/');
    if (p == std::string_view::npos) {
        seg.assign(path);
        rest = {};
    } else {
        seg.assign(path.substr(0, p));
        rest = path.substr(p + 1);
    }
    return true;
}

// 把用户输入的名称转成安全文件名主干：非法字符替换为 '_'，去掉尾部空格/点，
// 限制长度（UTF-8 字符边界），保留中文等非 ASCII 字符。
std::string sanitizeFileStem(std::string const& name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name) {
        if (c < 0x20 || c == 0x7F) {
            out.push_back('_');
            continue;
        }
        switch (c) {
        case '<':
        case '>':
        case ':':
        case '"':
        case '/':
        case '\\':
        case '|':
        case '?':
        case '*':
            out.push_back('_');
            break;
        default:
            out.push_back(static_cast<char>(c));
            break;
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    size_t a = 0;
    while (a < out.size() && out[a] == ' ') ++a;
    out.erase(0, a);

    constexpr size_t kMaxStemBytes = 80;
    if (out.size() > kMaxStemBytes) {
        size_t n = kMaxStemBytes;
        while (n > 0 && (static_cast<unsigned char>(out[n]) & 0xC0) == 0x80) --n;
        out.resize(n);
        while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    }
    return out;
}

// Windows 保留设备名（CON/PRN/AUX/NUL/COM1-9/LPT1-9）
bool isReservedStem(std::string const& stem) {
    std::string const up = toLower(stem);
    if (up == "con" || up == "prn" || up == "aux" || up == "nul") return true;
    if (up.size() == 4 && (up.rfind("com", 0) == 0 || up.rfind("lpt", 0) == 0)) {
        char const d = up[3];
        if (d >= '1' && d <= '9') return true;
    }
    return false;
}

// UTF-8 std::string <-> std::filesystem::path（Windows 下走宽字符，中文文件名不乱码）
std::filesystem::path utf8ToPath(std::string const& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<char8_t const*>(s.data()), s.size()));
}

std::string pathToUtf8(std::filesystem::path const& p) {
    std::u8string const u = p.u8string();
    return std::string(reinterpret_cast<char const*>(u.data()), u.size());
}

std::filesystem::path snippetsDir() {
    auto mod = ll::mod::NativeMod::current();
    if (!mod) return {};
    return mod->getModDir() / "snippets";
}

bool readTextFile(std::filesystem::path const& path, std::string& out, std::string& err) {
    std::error_code ec;
    auto const      sz = std::filesystem::file_size(path, ec);
    if (ec) {
        err = "无法读取文件信息";
        return false;
    }
    constexpr std::uintmax_t kMaxBytes = 4ULL * 1024ULL * 1024ULL;
    if (sz > kMaxBytes) {
        err = "文件过大";
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "无法打开文件";
        return false;
    }
    out.assign(static_cast<size_t>(sz), '\0');
    if (sz > 0) {
        in.read(out.data(), static_cast<std::streamsize>(sz));
        if (!in || in.gcount() != static_cast<std::streamsize>(sz)) {
            err = "读取文件失败";
            return false;
        }
    }
    return true;
}

// 解析片段 JSON：{"name","description","snbt","version"}。
// 只做结构与类型检查，不在这里解析 SNBT。
bool parseSnippetJson(
    std::string const& text,
    std::string const& fallbackName,
    std::string&       nameOut,
    std::string&       descOut,
    std::string&       snbtOut,
    bool&              rootOut,
    std::string&       errOut
) {
    rootOut = false;
    try {
        nlohmann::json j = nlohmann::json::parse(text);
        if (!j.is_object()) {
            errOut = "JSON 顶层必须是对象";
            return false;
        }
        nameOut = fallbackName;
        auto itName = j.find("name");
        if (itName != j.end() && itName->is_string()) {
            std::string n = itName->get<std::string>();
            if (!n.empty()) nameOut = std::move(n);
        }
        auto itDesc = j.find("description");
        if (itDesc != j.end() && itDesc->is_string()) {
            descOut = itDesc->get<std::string>();
        }
        auto itSnbt = j.find("snbt");
        if (itSnbt == j.end() || !itSnbt->is_string()) {
            errOut = "缺少字符串字段 snbt";
            return false;
        }
        snbtOut = itSnbt->get<std::string>();
        auto itRoot = j.find("root");
        if (itRoot != j.end() && itRoot->is_boolean()) rootOut = itRoot->get<bool>();
        return true;
    } catch (std::exception const& e) {
        errOut = utf8Truncate(std::string("JSON 解析失败：") + e.what(), 180);
        return false;
    } catch (...) {
        errOut = "JSON 解析失败";
        return false;
    }
}

void drawBadge(Tag::Type type) {
    char const* label = "?";
    ImU32       color = IM_COL32(120, 120, 120, 255);
    switch (type) {
    case Tag::Compound:  label = "C";  color = IM_COL32(150, 90, 220, 255); break;
    case Tag::String:    label = "S";  color = IM_COL32(70, 160, 90, 255); break;
    case Tag::Byte:      label = "B";  color = IM_COL32(70, 120, 200, 255); break;
    case Tag::Short:     label = "H";  color = IM_COL32(60, 150, 170, 255); break;
    case Tag::Int:       label = "I";  color = IM_COL32(40, 150, 150, 255); break;
    case Tag::Int64:     label = "L";  color = IM_COL32(140, 160, 60, 255); break;
    case Tag::Float:     label = "F";  color = IM_COL32(200, 130, 60, 255); break;
    case Tag::Double:    label = "D";  color = IM_COL32(200, 100, 80, 255); break;
    case Tag::List:      label = "A";  color = IM_COL32(180, 90, 120, 255); break;
    case Tag::ByteArray: label = "BA"; color = IM_COL32(120, 100, 160, 255); break;
    case Tag::IntArray:  label = "IA"; color = IM_COL32(120, 100, 160, 255); break;
    default: break;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2      p  = ImGui::GetCursorScreenPos();
    ImVec2      ts = ImGui::CalcTextSize(label);
    float       h  = ImGui::GetTextLineHeight() + 2.0f;
    float       w  = std::max(h, ts.x + 6.0f);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), color, 3.0f);
    dl->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, p.y + 1.0f), IM_COL32(255, 255, 255, 255), label);
    ImGui::Dummy(ImVec2(w, h));
}

} // namespace

// ---- 添加子标签：类型表与取值解析 ----
Tag::Type const kAddChildTypes[] = {
    Tag::Byte,
    Tag::Short,
    Tag::Int,
    Tag::Int64,
    Tag::Float,
    Tag::Double,
    Tag::String,
    Tag::List,
    Tag::Compound
};
char const* const kAddChildTypeNames[] = {
    "Byte",
    "Short",
    "Int",
    "Int64",
    "Float",
    "Double",
    "String",
    "List",
    "Compound"
};
constexpr int kAddChildTypeCount = static_cast<int>(sizeof(kAddChildTypes) / sizeof(kAddChildTypes[0]));

bool parseIntegerText(std::string const& text, long long& out) {
    std::string s = trimCopy(text);
    if (s.empty()) return false;
    char*     end = nullptr;
    errno         = 0;
    long long v   = std::strtoll(s.c_str(), &end, 0);
    if (end == s.c_str() || *end != '\0' || errno == ERANGE) return false;
    out = v;
    return true;
}

bool parseIntegerRange(std::string const& text, long long lo, long long hi, long long& out, std::string& err) {
    if (!parseIntegerText(text, out)) {
        err = "值不是合法整数（可用十进制或 0x 十六进制）";
        return false;
    }
    if (out < lo || out > hi) {
        err = "值超出范围（允许 " + std::to_string(lo) + " ~ " + std::to_string(hi) + "）";
        return false;
    }
    return true;
}

bool parseFloatingText(std::string const& text, double& out) {
    std::string s = trimCopy(text);
    if (s.empty()) return false;
    char*  end = nullptr;
    errno      = 0;
    double v   = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0' || errno == ERANGE) return false;
    out = v;
    return true;
}

bool buildChildValue(Tag::Type type, std::string const& text, CompoundTagVariant& out, std::string& err) {
    switch (type) {
    case Tag::Byte: {
        long long v = 0;
        if (!parseIntegerRange(text, -128, 127, v, err)) return false;
        ByteTag t{};
        t.data = static_cast<schar>(v);
        out    = CompoundTagVariant(t);
        return true;
    }
    case Tag::Short: {
        long long v = 0;
        if (!parseIntegerRange(text, -32768, 32767, v, err)) return false;
        ShortTag t{};
        t.data = static_cast<short>(v);
        out    = CompoundTagVariant(t);
        return true;
    }
    case Tag::Int: {
        long long v = 0;
        if (!parseIntegerRange(text, -2147483648LL, 2147483647LL, v, err)) return false;
        IntTag t{};
        t.data = static_cast<int>(v);
        out    = CompoundTagVariant(t);
        return true;
    }
    case Tag::Int64: {
        long long v = 0;
        if (!parseIntegerText(text, v)) {
            err = "值不是合法整数（可用十进制或 0x 十六进制）";
            return false;
        }
        Int64Tag t{};
        t.data = static_cast<int64>(v);
        out    = CompoundTagVariant(t);
        return true;
    }
    case Tag::Float: {
        double v = 0;
        if (!parseFloatingText(text, v)) {
            err = "值不是合法浮点数";
            return false;
        }
        FloatTag t{};
        t.data = static_cast<float>(v);
        out    = CompoundTagVariant(t);
        return true;
    }
    case Tag::Double: {
        double v = 0;
        if (!parseFloatingText(text, v)) {
            err = "值不是合法浮点数";
            return false;
        }
        DoubleTag t{};
        t.data = v;
        out    = CompoundTagVariant(t);
        return true;
    }
    case Tag::String: {
        out = CompoundTagVariant(std::string(text));
        return true;
    }
    case Tag::List:
    case Tag::Compound: {
        std::string s = trimCopy(text);
        if (s.empty()) {
            if (type == Tag::List) out = CompoundTagVariant(ListTag{});
            else out = CompoundTagVariant(CompoundTag{});
            return true;
        }
        auto parsed = CompoundTag::fromSnbt("__v:" + s);
        if (!parsed) {
            err = (type == Tag::List)
                    ? "值不是合法 SNBT 列表（例：[1, 2, 3]；留空 = 空列表）"
                    : "值不是合法 SNBT 复合标签（例：{a: 1}；留空 = 空 Compound）";
            return false;
        }
        auto& v = (*parsed)["__v"];
        if (v.getId() != type) {
            err = std::string("值类型与所选种类不符（得到 ") + tagTypeName(v.getId()) + "）";
            return false;
        }
        out = v;
        return true;
    }
    default:
        err = "不支持的标签种类";
        return false;
    }
}

std::string parentPathOf(std::string const& path) {
    size_t pos = path.rfind('/');
    return pos == std::string::npos ? std::string{} : path.substr(0, pos);
}

bool NbtTreeView::loadFromSnbt(std::string_view snbt) {
    if (!mEmbedded) inv::close();
    auto parsed = CompoundTag::fromSnbt(snbt);
    if (!parsed) {
        mLoaded = false;
        mSelected.clear();
        mCtxPath.clear();
        mRightDragActive = false;
        mCtxPopupPending = false;
        mCloseModals     = true;
        return false;
    }
    mRoot = std::move(*parsed);
    mLoaded = true;
    mDirty = false;
    mBaselineSnbt = toSnbt();
    mUndo.clear();
    mRedo.clear();
    mPendingEditSnapshot = false;
    mLastScrollMax = 0.0f;
    mScrollActive = false;
    mScrollShown = mScrollTarget = mLastScroll = 0.0f;
    mBufs.clear();
    mSelected.clear();
    mCtxPath.clear();
    mRightDragActive = false;
    mCtxPopupPending = false;
    mStatus.clear();
    mStatusError = false;
    mExportError.clear();
    mImportError.clear();
    mCloseModals = true;
    return true;
}

std::string NbtTreeView::toSnbt() const {
    if (!mLoaded) return {};
    return mRoot.toSnbt(SnbtFormat::Jsonify);
}

void NbtTreeView::clear() {
    if (!mEmbedded) inv::close();
    mRoot = CompoundTag{};
    mLoaded = false;
    mDirty = false;
    mBaselineSnbt.clear();
    mUndo.clear();
    mRedo.clear();
    mPendingEditSnapshot = false;
    mLastScrollMax = 0.0f;
    mScrollActive = false;
    mScrollShown = mScrollTarget = mLastScroll = 0.0f;
    mBufs.clear();
    mSelected.clear();
    mCtxPath.clear();
    mRightDragActive = false;
    mCtxPopupPending = false;
    mStatus.clear();
    mStatusError = false;
    mExportError.clear();
    mImportError.clear();
    mCloseModals = true;
}

std::vector<char>& NbtTreeView::bufFor(std::string const& key, std::string const& initial, size_t minSize) {
    uint64_t h = std::hash<std::string>{}(key);
    auto     it = mBufs.find(h);
    if (it == mBufs.end()) {
        std::vector<char> buf(std::max(initial.size() + 1, minSize), 0);
        std::memcpy(buf.data(), initial.data(), initial.size());
        it = mBufs.emplace(h, std::move(buf)).first;
    }
    return it->second;
}

void NbtTreeView::eraseBuf(std::string const& key) { mBufs.erase(std::hash<std::string>{}(key)); }

void NbtTreeView::setStatus(bool error, std::string const& msg) {
    mStatus      = msg;
    mStatusError = error;
    diag::log("NbtTreeView: %s%s", error ? "WARN: " : "INFO: ", msg.c_str());
}

void NbtTreeView::warn(std::string const& msg) { setStatus(true, msg); }

void NbtTreeView::info(std::string const& msg) { setStatus(false, msg); }

std::string NbtTreeView::valueSummary(CompoundTagVariant const& var) const {
    char tmp[128];
    switch (var.getId()) {
    case Tag::Byte:
        std::snprintf(tmp, sizeof(tmp), "%d", static_cast<int>(var.get<ByteTag>().data));
        return tmp;
    case Tag::Short:
        std::snprintf(tmp, sizeof(tmp), "%d", static_cast<int>(var.get<ShortTag>().data));
        return tmp;
    case Tag::Int:
        std::snprintf(tmp, sizeof(tmp), "%d", var.get<IntTag>().data);
        return tmp;
    case Tag::Int64:
        std::snprintf(tmp, sizeof(tmp), "%lld", static_cast<long long>(var.get<Int64Tag>().data));
        return tmp;
    case Tag::Float:
        std::snprintf(tmp, sizeof(tmp), "%g", static_cast<double>(var.get<FloatTag>().data));
        return tmp;
    case Tag::Double:
        std::snprintf(tmp, sizeof(tmp), "%g", var.get<DoubleTag>().data);
        return tmp;
    case Tag::String:
        return var.get<StringTag>();
    case Tag::Compound:
        std::snprintf(tmp, sizeof(tmp), "{%zu}", var.get<CompoundTag>().size());
        return tmp;
    case Tag::List:
        std::snprintf(tmp, sizeof(tmp), "[%zu]", var.get<ListTag>().size());
        return tmp;
    default:
        return {};
    }
}

bool NbtTreeView::matches(std::string const& name, CompoundTagVariant const& var) const {
    if (mSearch[0] == 0) return true;
    std::string filter = toLower(mSearch);
    if (toLower(name).find(filter) != std::string::npos) return true;

    switch (var.getId()) {
    case Tag::Compound:
        for (auto const& kv : var.get<CompoundTag>().mTags) {
            if (matches(kv.first, kv.second)) return true;
        }
        return false;
    case Tag::List:
        for (auto const& el : var.get<ListTag>()) {
            if (!el) continue;
            CompoundTagVariant tmp{el};
            if (matches("", tmp)) return true;
        }
        return false;
    default:
        return toLower(valueSummary(var)).find(filter) != std::string::npos;
    }
}

// ---------------------------------------------------------------------------
// 路径解析 / 选择 / 上下文目标
// ---------------------------------------------------------------------------

bool NbtTreeView::resolveInCompound(CompoundTag& comp, std::string_view rest, NodeRef& out) {
    std::string       seg;
    std::string_view  tail;
    if (!nextSegment(rest, seg, tail)) return false;
    auto it = comp.mTags.find(seg);
    if (it == comp.mTags.end()) return false;
    if (tail.empty()) {
        out                = NodeRef{};
        out.var            = &it->second;
        out.parentCompound = &comp;
        out.key            = seg;
        return true;
    }
    switch (it->second.getId()) {
    case Tag::Compound:
        return resolveInCompound(it->second.get<CompoundTag>(), tail, out);
    case Tag::List:
        return resolveInList(it->second.get<ListTag>(), tail, out);
    default:
        return false;
    }
}

bool NbtTreeView::resolveInList(ListTag& list, std::string_view rest, NodeRef& out) {
    std::string      seg;
    std::string_view tail;
    if (!nextSegment(rest, seg, tail)) return false;
    if (!isAllDigits(seg)) return false;
    unsigned long long idx = 0;
    for (char c : seg) {
        idx = idx * 10ULL + static_cast<unsigned long long>(c - '0');
        if (idx > static_cast<unsigned long long>(list.size())) return false;
    }
    if (idx >= list.size()) return false;
    auto& ptr = list[static_cast<size_t>(idx)];
    if (!ptr) return false;
    if (tail.empty()) {
        out            = NodeRef{};
        out.elem       = &ptr;
        out.parentList = &list;
        out.index      = static_cast<size_t>(idx);
        return true;
    }
    Tag* t = ptr.get();
    if (!t) return false;
    switch (t->getId()) {
    case Tag::Compound:
        return resolveInCompound(*static_cast<CompoundTag*>(t), tail, out);
    case Tag::List:
        return resolveInList(*static_cast<ListTag*>(t), tail, out);
    default:
        return false;
    }
}

NbtTreeView::NodeRef NbtTreeView::resolvePath(std::string const& path) {
    NodeRef out;
    if (path.empty()) {
        out.root = true;
        return out;
    }
    if (!resolveInCompound(mRoot, path, out)) return NodeRef{};
    return out;
}

bool NbtTreeView::resolvePasteDest(std::string const& contextPath, PasteDest& out, std::string& whyNot) {
    out = PasteDest{};
    whyNot.clear();
    if (contextPath.empty()) {
        out.comp = &mRoot;
        out.desc = "根 Compound";
        return true;
    }
    NodeRef ref = resolvePath(contextPath);
    if (!ref.valid()) {
        whyNot = "上下文目标节点已不存在";
        return false;
    }
    if (ref.var) {
        if (ref.var->getId() == Tag::Compound) {
            out.comp = &ref.var->get<CompoundTag>();
            out.desc = contextPath;
            return true;
        }
        if (ref.var->getId() == Tag::List) {
            // 目标本身是列表：粘贴 = 向列表末尾追加元素（修复“复制列表内 Compound 粘贴到该列表却落到上一级”）
            out.list = &ref.var->get<ListTag>();
            out.desc = contextPath;
            return true;
        }
        if (ref.parentCompound) {
            out.comp = ref.parentCompound;
            out.desc = parentPathOf(contextPath);
            if (out.desc.empty()) out.desc = "根 Compound";
            return true;
        }
        whyNot = "父节点不是 Compound";
        return false;
    }
    if (ref.elem) {
        Tag* t = ref.elem->get();
        if (t && t->getId() == Tag::Compound) {
            out.comp = static_cast<CompoundTag*>(t);
            out.desc = contextPath;
            return true;
        }
        if (t && t->getId() == Tag::List) {
            out.list = static_cast<ListTag*>(t);
            out.desc = contextPath;
            return true;
        }
        if (ref.parentList) {
            // 列表里的普通元素：粘到它所在的列表末尾
            out.list = ref.parentList;
            out.desc = parentPathOf(contextPath);
            if (out.desc.empty()) out.desc = "根 Compound";
            return true;
        }
        whyNot = "列表元素已失效";
        return false;
    }
    whyNot = "上下文目标不是 Compound 或 List";
    return false;
}

CompoundTag* NbtTreeView::pasteTarget(std::string& whyNot) {
    PasteDest d;
    if (!resolvePasteDest(mCtxPath, d, whyNot)) return nullptr;
    if (!d.comp) {
        whyNot = "目标是 List（此操作只支持 Compound 目标）";
        return nullptr;
    }
    return d.comp;
}

// ---------------------------------------------------------------------------
// 撤销 / 重做
// ---------------------------------------------------------------------------

void NbtTreeView::pushUndo(std::string const& label) {
    if (!mLoaded) return;
    Snapshot s;
    s.root  = mRoot;
    s.label = label;
    if (mUndo.size() >= kMaxUndo) mUndo.erase(mUndo.begin());
    mUndo.push_back(std::move(s));
    mRedo.clear();
}

void NbtTreeView::popUndo() {
    if (!mUndo.empty()) mUndo.pop_back();
}

void NbtTreeView::restoreSnapshot(CompoundTag const& root) {
    if (!mEmbedded) inv::close();
    mRoot = root;
    mBufs.clear();
    mSelected.clear();
    mCtxPath.clear();
    mRightDragActive      = false;
    mCtxPopupPending      = false;
    mRequestExportModal   = false;
    mRequestImportModal   = false;
    mRequestAddChildModal = false;
    mPendingEditSnapshot  = false;
    mCloseModals          = true;
    pruneSelection();
    refreshDirtyFromBaseline();
}

void NbtTreeView::refreshDirtyFromBaseline() {
    mDirty = mLoaded && toSnbt() != mBaselineSnbt;
}

bool NbtTreeView::doUndo() {
    if (!mLoaded) return false;
    if (mUndo.empty()) {
        info("没有可撤销的操作");
        return false;
    }
    Snapshot    cur;
    cur.root  = std::move(mRoot);
    cur.label = mUndo.back().label;
    if (mRedo.size() >= kMaxUndo) mRedo.erase(mRedo.begin());
    mRedo.push_back(std::move(cur));

    CompoundTag restored = std::move(mUndo.back().root);
    std::string lbl      = mUndo.back().label;
    mUndo.pop_back();
    restoreSnapshot(restored);
    info("已撤销：" + lbl + "（还可撤销 " + std::to_string(mUndo.size()) + " 步）");
    return true;
}

bool NbtTreeView::doRedo() {
    if (!mLoaded) return false;
    if (mRedo.empty()) {
        info("没有可重做的操作");
        return false;
    }
    Snapshot    cur;
    cur.root  = std::move(mRoot);
    cur.label = mRedo.back().label;
    if (mUndo.size() >= kMaxUndo) mUndo.erase(mUndo.begin());
    mUndo.push_back(std::move(cur));

    CompoundTag restored = std::move(mRedo.back().root);
    std::string lbl      = mRedo.back().label;
    mRedo.pop_back();
    restoreSnapshot(restored);
    info("已重做：" + lbl + "（还可重做 " + std::to_string(mRedo.size()) + " 步）");
    return true;
}

void NbtTreeView::noteInlineActivated() {
    // 行内控件刚激活：先暂存编辑前整棵树，等真正发生改动时再入撤销栈（避免“点进输入框但没改”留下空撤销步）
    mPendingEditRoot     = mRoot;
    mPendingEditSnapshot = true;
}

void NbtTreeView::recordInlineUndo() {
    if (!mPendingEditSnapshot) return;
    mPendingEditSnapshot = false;
    Snapshot s;
    s.root  = std::move(mPendingEditRoot);
    s.label = "行内编辑";
    if (mUndo.size() >= kMaxUndo) mUndo.erase(mUndo.begin());
    mUndo.push_back(std::move(s));
    mRedo.clear();
}

void NbtTreeView::pruneSelection() {
    for (auto it = mSelected.begin(); it != mSelected.end();) {
        if (!resolvePath(*it).valid()) {
            it = mSelected.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<std::string> NbtTreeView::orderedSelection(bool forDelete) const {
    std::vector<std::string> v(mSelected.begin(), mSelected.end());
    if (forDelete) {
        // 先删深层节点；同一列表内下标大的先删
        std::sort(v.begin(), v.end(), [](std::string const& a, std::string const& b) {
            int const da = pathDepth(a);
            int const db = pathDepth(b);
            if (da != db) return da > db;
            return naturalPathLess(b, a);
        });
    } else {
        std::sort(v.begin(), v.end(), [](std::string const& a, std::string const& b) {
            return naturalPathLess(a, b);
        });
    }
    return v;
}

// ---------------------------------------------------------------------------
// 复制 / 删除 / 粘贴 / 替换
// ---------------------------------------------------------------------------

void NbtTreeView::doCopy() {
    if (mSelected.empty()) {
        warn("复制失败：没有选中节点");
        return;
    }
    std::vector<ClipEntry> entries;
    std::vector<std::string> srcPaths;
    for (auto const& path : orderedSelection(false)) {
        NodeRef ref = resolvePath(path);
        if (!ref.valid()) continue;
        ClipEntry e;
        if (ref.var) {
            e.name  = ref.key;
            e.value = *ref.var;
        } else if (ref.elem) {
            e.name  = "#" + std::to_string(ref.index);
            e.value = CompoundTagVariant(*ref.elem);
        } else {
            continue;
        }
        srcPaths.push_back(path);
        entries.push_back(std::move(e));
    }
    if (entries.empty()) {
        warn("复制失败：选中的节点已失效");
        return;
    }
    mClipboard       = std::move(entries);
    mClipSourcePaths = std::move(srcPaths);
    info("已复制 " + std::to_string(mClipboard.size()) + " 个节点到剪贴板（Ctrl+V 粘贴）");
}

void NbtTreeView::doCut() {
    if (mSelected.empty()) {
        warn("剪切失败：没有选中节点");
        return;
    }
    // 记录父级作为下一次键盘粘贴的默认目标：Ctrl+X 后直接 Ctrl+V = 放回原处/追加回原列表
    std::string const restoreTarget = parentPathOf(*mSelected.begin());
    doCopy();
    if (mStatusError) return; // 复制失败
    size_t const n = mClipboard.size();
    doDelete();
    mCtxPath = restoreTarget;
    if (!mStatusError) info("已剪切 " + std::to_string(n) + " 个节点到剪贴板（Ctrl+V 粘贴到原位置或新的右键目标，Ctrl+Z 可撤销）");
}

void NbtTreeView::doDelete() {
    if (mSelected.empty()) {
        warn("删除失败：没有选中节点");
        return;
    }
    // 先确认至少有一个可删除节点，避免无操作却清空重做栈
    size_t validCount = 0;
    for (auto const& path : orderedSelection(true)) {
        NodeRef ref = resolvePath(path);
        if (ref.valid() && !ref.root) ++validCount;
    }
    if (validCount == 0) {
        warn("删除失败：未找到可删除的节点");
        return;
    }
    pushUndo("删除");
    size_t removed = 0;
    size_t failed  = 0;
    for (auto const& path : orderedSelection(true)) {
        NodeRef ref = resolvePath(path);
        if (!ref.valid() || ref.root) {
            ++failed;
            continue;
        }
        if (ref.var) {
            if (ref.parentCompound && ref.parentCompound->erase(ref.key)) {
                ++removed;
            } else {
                ++failed;
            }
        } else if (ref.elem) {
            if (ref.parentList && ref.index < ref.parentList->size()) {
                ref.parentList->erase(ref.parentList->begin() + static_cast<std::ptrdiff_t>(ref.index));
                if (ref.parentList->empty()) ref.parentList->mType = Tag::End;
                ++removed;
            } else {
                ++failed;
            }
        } else {
            ++failed;
        }
    }
    mSelected.clear();
    mCtxPath.clear();
    if (removed == 0) {
        popUndo(); // 没删掉任何东西，撤销栈不保留空步
        warn("删除失败：未找到可删除的节点");
        return;
    }
    mBufs.clear();
    markDirty();
    if (failed > 0) {
        warn("已删除 " + std::to_string(removed) + " 个节点，" + std::to_string(failed) + " 个节点已失效被跳过（Ctrl+Z 可撤销）");
    } else {
        info("已删除 " + std::to_string(removed) + " 个节点（Ctrl+Z 可撤销）");
    }
}

void NbtTreeView::doPaste() {
    if (mClipboard.empty()) {
        warn("粘贴失败：剪贴板为空（先复制选中的节点：右键菜单或 Ctrl+C）");
        return;
    }
    PasteDest   dest;
    std::string why;
    if (!resolvePasteDest(mCtxPath, dest, why)) {
        warn("粘贴失败：" + why);
        return;
    }

    // 1) 目标为 Compound：按节点名写入（同名 key 覆盖）
    if (dest.comp) {
        bool pushed = false;
        size_t n    = 0;
        for (auto const& e : mClipboard) {
            if (!pushed) {
                pushUndo("粘贴");
                pushed = true;
            }
            std::string key = e.name;
            if (key.empty()) key = "node";
            else if (key[0] == '#') key = "element" + key.substr(1); // 列表元素粘到 Compound：#0 → element0
            (*dest.comp)[key] = e.value;
            ++n;
        }
        mBufs.clear();
        pruneSelection();
        markDirty();
        info("已粘贴 " + std::to_string(n) + " 个节点到 " + dest.desc + "（同名 key 已覆盖；Ctrl+Z 可撤销）");
        return;
    }

    // 2) 目标为 List：向列表末尾追加元素（需与列表元素类型一致）
    if (dest.list) {
        ListTag*    list     = dest.list;
        Tag::Type   expected = list->mType;
        size_t      n        = 0;
        size_t      skipped  = 0;
        std::string reason;
        bool        pushed = false;
        for (auto const& e : mClipboard) {
            Tag::Type const t = e.value.getId();
            if (expected != Tag::End && t != expected) {
                ++skipped;
                if (reason.empty()) {
                    reason = std::string("列表元素类型是 ") + tagTypeName(expected) + "，不能追加 " + tagTypeName(t);
                }
                continue;
            }
            if (!pushed) {
                pushUndo("粘贴");
                pushed = true;
            }
            list->push_back(UniqueTagPtr(e.value)); // 深拷贝，剪贴板仍可复用
            if (expected == Tag::End) {
                expected   = t;
                list->mType = t;
            }
            ++n;
        }
        if (n == 0) {
            warn("粘贴失败：目标列表没有可追加的元素（" + reason + "）");
            return;
        }
        mBufs.clear();
        pruneSelection();
        markDirty();
        std::string msg = "已向列表 " + dest.desc + " 末尾追加 " + std::to_string(n) + " 个元素（Ctrl+Z 可撤销）";
        if (skipped > 0) msg += "；跳过 " + std::to_string(skipped) + " 项（" + reason + "）";
        if (skipped > 0) warn(msg);
        else info(msg);
        return;
    }

    warn("粘贴失败：目标不是 Compound 或 List");
}

void NbtTreeView::doPasteKeyboard() {
    // 键盘 Ctrl+V：目标 = 当前上下文目标（有效时）；否则单个选中节点；否则根。
    // 若目标正好是刚复制/剪切的那一组节点本身 → 改为粘贴到它们的父级（同级新增 / 列表末尾追加），
    // 这样 Ctrl+C 后直接 Ctrl+V 表现为“复制一份到同级/同列表”，而不是粘进节点自己内部。
    if (!mClipboard.empty()) {
        std::string target;
        if (!mCtxPath.empty() && resolvePath(mCtxPath).valid()) target = mCtxPath;
        else if (mSelected.size() == 1) target = *mSelected.begin();

        bool const sameAsSource =
            !target.empty()
            && ((mClipSourcePaths.size() == 1 && target == mClipSourcePaths.front())
                || (!mClipSourcePaths.empty()
                    && mSelected == std::set<std::string>(mClipSourcePaths.begin(), mClipSourcePaths.end())));
        if (sameAsSource) target = parentPathOf(target);
        mCtxPath = std::move(target);
    }
    doPaste();
}

void NbtTreeView::doReplace() {
    if (mClipboard.empty()) {
        warn("替换失败：剪贴板为空（先右键复制作为替换源的节点）");
        return;
    }
    if (mSelected.empty()) {
        warn("替换失败：没有选中节点");
        return;
    }
    std::vector<std::string> const paths = orderedSelection(false);
    size_t const                   limit = std::min(paths.size(), mClipboard.size());

    size_t      replaced = 0;
    size_t      skipped  = 0; // 类型不匹配
    size_t      invalid  = 0; // 节点失效
    std::string reason;       // 第一条跳过原因
    bool        pushed   = false;

    for (size_t i = 0; i < limit; ++i) {
        NodeRef const&           ref = resolvePath(paths[i]);
        CompoundTagVariant const& src = mClipboard[i].value;
        if (!ref.valid() || ref.root) {
            ++invalid;
            if (reason.empty()) reason = "节点已失效";
            continue;
        }
        if (ref.var) {
            if (!pushed) {
                pushUndo("替换");
                pushed = true;
            }
            *ref.var = src;
            ++replaced;
            continue;
        }
        if (ref.elem) {
            ListTag* list = ref.parentList;
            if (!list || ref.index >= list->size() || !*ref.elem) {
                ++invalid;
                if (reason.empty()) reason = "列表元素已失效";
                continue;
            }
            // 列表是强类型：以 ListTag::mType 为准（异常情况下退回当前元素类型）
            Tag::Type expected = list->mType;
            if (expected == Tag::End) expected = (*ref.elem)->getId();
            if (src.getId() != expected) {
                ++skipped;
                if (reason.empty()) {
                    reason = std::string("列表元素类型不一致（期望 ") + tagTypeName(expected) + "，实际 "
                           + tagTypeName(src.getId()) + "）";
                }
                continue;
            }
            if (!pushed) {
                pushUndo("替换");
                pushed = true;
            }
            (*ref.elem) = src; // 保持列表类型不变
            ++replaced;
            continue;
        }
        ++invalid;
        if (reason.empty()) reason = "节点已失效";
    }

    if (replaced == 0 && pushed) popUndo();
    if (replaced > 0) {
        mBufs.clear();
        markDirty();
        pruneSelection();
    }

    std::string msg;
    if (replaced == 0) {
        msg = "替换失败：没有节点被替换";
        if (skipped > 0) msg += "（" + std::to_string(skipped) + " 项类型不匹配，跳过）";
        if (invalid > 0) msg += "（" + std::to_string(invalid) + " 项已失效）";
        if (!reason.empty()) msg += "：" + reason;
        warn(msg);
        return;
    }
    msg = "已替换 " + std::to_string(replaced) + " 个节点（Ctrl+Z 可撤销）";
    if (limit < paths.size()) {
        msg += "；剪贴板仅 " + std::to_string(mClipboard.size()) + " 项，其余 "
             + std::to_string(paths.size() - limit) + " 个选中节点未替换";
    }
    if (skipped > 0 || invalid > 0) {
        msg += "；跳过 " + std::to_string(skipped + invalid) + " 项";
        if (skipped > 0) msg += "（类型不匹配）";
        if (invalid > 0) msg += "（已失效）";
        if (!reason.empty()) msg += "：" + reason;
        warn(msg);
    } else {
        info(msg);
    }
}

// ---------------------------------------------------------------------------
// 添加子标签
// ---------------------------------------------------------------------------

bool NbtTreeView::prepareAddChildTarget() {
    mAddTargetIsList = false;
    mAddTargetDesc.clear();

    if (mCtxPath.empty()) {
        mAddTargetDesc = "根 Compound";
        return true;
    }
    NodeRef ref = resolvePath(mCtxPath);
    if (!ref.valid()) {
        warn("添加失败：上下文目标节点已失效");
        return false;
    }
    if (ref.var) {
        if (ref.var->getId() == Tag::Compound) {
            mAddTargetDesc = mCtxPath;
            return true;
        }
        if (ref.var->getId() == Tag::List) {
            mAddTargetIsList = true;
            mAddTargetDesc   = mCtxPath;
            // 已有元素类型的列表：种类联动到该类型，避免添加后类型不一致
            Tag::Type const lt = ref.var->get<ListTag>().mType;
            if (lt != Tag::End) {
                for (int i = 0; i < kAddChildTypeCount; ++i) {
                    if (kAddChildTypes[i] == lt) {
                        mAddTypeIdx = i;
                        break;
                    }
                }
            }
            return true;
        }
        if (ref.parentCompound) {
            mAddTargetDesc = parentPathOf(mCtxPath);
            if (mAddTargetDesc.empty()) mAddTargetDesc = "根 Compound";
            return true;
        }
    } else if (ref.elem) {
        Tag* t = ref.elem->get();
        if (t && t->getId() == Tag::Compound) {
            mAddTargetDesc = mCtxPath;
            return true;
        }
    }
    warn("添加失败：请右键 Compound / List 节点（或空白处）再添加子标签");
    return false;
}

bool NbtTreeView::doAddChild() {
    CompoundTag* targetComp = nullptr;
    ListTag*     targetList = nullptr;

    if (mCtxPath.empty()) {
        targetComp = &mRoot;
    } else {
        NodeRef ref = resolvePath(mCtxPath);
        if (!ref.valid()) {
            mAddError = "目标节点已失效，请关闭后重新右键";
            return false;
        }
        if (ref.var) {
            if (ref.var->getId() == Tag::Compound) targetComp = &ref.var->get<CompoundTag>();
            else if (ref.var->getId() == Tag::List) targetList = &ref.var->get<ListTag>();
            else if (ref.parentCompound) targetComp = ref.parentCompound;
        } else if (ref.elem) {
            Tag* t = ref.elem->get();
            if (t && t->getId() == Tag::Compound) targetComp = static_cast<CompoundTag*>(t);
        }
    }
    if (!targetComp && !targetList) {
        mAddError = "目标不是 Compound 或 List，无法添加";
        return false;
    }

    int const       typeIdx = std::clamp(mAddTypeIdx, 0, kAddChildTypeCount - 1);
    Tag::Type const type    = kAddChildTypes[typeIdx];

    CompoundTagVariant value;
    std::string        err;
    if (!buildChildValue(type, mAddValue, value, err)) {
        mAddError = err;
        return false;
    }

    if (targetComp) {
        std::string name = trimCopy(mAddName);
        if (name.empty()) {
            mAddError = "标签名称不能为空";
            return false;
        }
        bool existed = targetComp->mTags.find(name) != targetComp->mTags.end();
        pushUndo("添加子标签");
        (*targetComp)[name] = std::move(value);
        mBufs.clear();
        pruneSelection();
        markDirty();
        if (existed) info("已添加子标签「" + name + "」（覆盖同名旧值；Ctrl+Z 可撤销）");
        else info("已添加子标签「" + name + "」(" + tagTypeName(type) + "；Ctrl+Z 可撤销)");
        return true;
    }

    // 追加到列表
    Tag::Type const expected = targetList->mType;
    if (expected != Tag::End && expected != type) {
        mAddError = std::string("列表元素类型是 ") + tagTypeName(expected) + "，不能添加 " + tagTypeName(type);
        return false;
    }
    pushUndo("添加子标签");
    targetList->push_back(UniqueTagPtr(value));
    if (expected == Tag::End) targetList->mType = type;
    mBufs.clear();
    pruneSelection();
    markDirty();
    info(std::string("已向列表追加元素（") + tagTypeName(type) + "；Ctrl+Z 可撤销）");
    return true;
}

bool NbtTreeView::quickAddTag(std::string const& name) {
    if (!mLoaded) {
        warn("尚未载入 NBT，无法添加 tag");
        return false;
    }
    auto makeEnchEntry = []() {
        CompoundTag e;
        e.putShort("id", static_cast<short>(0));  // 0 = 保护（Protection）
        e.putShort("lvl", static_cast<short>(1)); // 等级 1
        return e;
    };
    // ench 特殊：不存在则创建含 1 条附魔的 List<Compound>；已存在则向其中再追加 1 条（不覆盖）
    if (name == "ench") {
        auto it = mRoot.mTags.find("ench");
        if (it == mRoot.mTags.end()) {
            ListTag list;
            list.mType = Tag::Compound;
            list.add(std::make_unique<CompoundTag>(makeEnchEntry()));
            pushUndo("快速添加 ench");
            mRoot["ench"] = CompoundTagVariant(std::move(list));
            mBufs.clear();
            pruneSelection();
            markDirty();
            info("已添加 tag「ench」并加入 1 条附魔（id=0 保护 / lvl=1；Ctrl+Z 可撤销）");
            return true;
        }
        if (it->second.getId() != Tag::List) {
            warn("tag 已包含「ench」但不是 List，未修改（可在树中手动编辑）");
            return false;
        }
        ListTag& list = it->second.get<ListTag>();
        if (list.mType != Tag::Compound && list.size() > 0) {
            warn("tag 内「ench」的元素不是 Compound，未修改（可在树中手动编辑）");
            return false;
        }
        pushUndo("快速添加 ench 条目");
        list.mType = Tag::Compound;
        list.add(std::make_unique<CompoundTag>(makeEnchEntry()));
        mBufs.clear();
        pruneSelection();
        markDirty();
        info("已向 ench 追加 1 条附魔（id=0 保护 / lvl=1；Ctrl+Z 可撤销）");
        return true;
    }
    if (mRoot.mTags.find(name) != mRoot.mTags.end()) {
        info("tag 已包含「" + name + "」（未覆盖；可在树中直接编辑）");
        return false;
    }
    CompoundTagVariant value;
    if (name == "display") {
        value = CompoundTagVariant(CompoundTag{});
    } else if (name == "Unbreakable") {
        ByteTag t{};
        t.data = 1;
        value  = CompoundTagVariant(t);
    } else if (name == "Damage") {
        IntTag t{};
        t.data = 0;
        value  = CompoundTagVariant(t);
    } else {
        warn("不支持的快速添加标签：" + name);
        return false;
    }

    pushUndo("快速添加标签");
    mRoot[name] = std::move(value);
    mBufs.clear();
    pruneSelection();
    markDirty();
    if (name == "display") info("已添加 tag「display」(Compound；Ctrl+Z 可撤销)");
    else if (name == "Unbreakable") info("已添加 tag「Unbreakable」= 1 (Byte；Ctrl+Z 可撤销)");
    else info("已添加 tag「Damage」= 0 (Int；Ctrl+Z 可撤销)");
    return true;
}

// ---------------------------------------------------------------------------
// 片段导出 / 导入
// ---------------------------------------------------------------------------

void NbtTreeView::openExportModal() {
    mExportError.clear();
    mExportRootMode = mSelected.find("") != mSelected.end();
    std::time_t t = std::time(nullptr);
    std::tm     tm{};
    localtime_s(&tm, &t);
    char stamp[32] = {};
    std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    std::snprintf(mExportName, sizeof(mExportName), "%s_%s", mExportRootMode ? "root" : "snippet", stamp);
    mExportDesc[0] = 0;
    ImGui::OpenPopup("##nbtExport");
}

bool NbtTreeView::doExportSnippet() {
    mExportError.clear();

    std::string const name = trimCopy(std::string(mExportName));
    std::string const desc = trimCopy(std::string(mExportDesc));
    if (name.empty()) {
        mExportError = "导出失败：名称不能为空";
        warn(mExportError);
        return false;
    }
    std::string const stem = sanitizeFileStem(name);
    if (stem.empty()) {
        mExportError = "导出失败：文件名非法（名称中没有任何可用字符）";
        warn(mExportError);
        return false;
    }
    if (isReservedStem(stem)) {
        mExportError = "导出失败：文件名非法（不能使用系统保留名称 " + stem + "）";
        warn(mExportError);
        return false;
    }

    // 1) 生成要导出的 Compound：根标签 = 整个 mRoot（无名称）；普通片段 = 选中节点包成 CompoundTag
    bool const  rootExport = mExportRootMode || (mSelected.find("") != mSelected.end());
    std::string snbt;
    size_t      count = 0;
    if (rootExport) {
        snbt  = mRoot.toSnbt(SnbtFormat::Jsonify);
        count = 1;
    } else {
        CompoundTag out;
        for (auto const& path : orderedSelection(false)) {
            NodeRef ref = resolvePath(path);
            if (!ref.valid() || ref.root) continue;
            std::string key;
            CompoundTagVariant value;
            if (ref.var) {
                key   = ref.key;
                value = *ref.var;
            } else if (ref.elem) {
                key   = "#" + std::to_string(ref.index);
                value = CompoundTagVariant(*ref.elem);
            } else {
                continue;
            }
            if (key.empty()) key = "node";
            if (out.contains(key)) {
                int n = 2;
                while (out.contains(key + "_" + std::to_string(n))) ++n;
                key += "_" + std::to_string(n);
            }
            out[key] = std::move(value);
            ++count;
        }
        if (count == 0) {
            mExportError = "导出失败：没有可导出的选中节点";
            warn(mExportError);
            return false;
        }
        snbt = out.toSnbt(SnbtFormat::Jsonify);
    }

    // 2) 校验生成的 SNBT 能解析回来
    auto const check = CompoundTag::fromSnbt(snbt);
    if (!check) {
        mExportError = "导出失败：生成的 SNBT 无法解析回来（已取消写文件）";
        warn(mExportError);
        return false;
    }

    // 3) 写 JSON：{"name","description","snbt","version":1}
    std::string text;
    try {
        nlohmann::json j;
        j["name"]        = name;
        j["description"] = desc;
        j["snbt"]        = snbt;
        j["version"]     = 1;
        j["root"]        = rootExport;
        text             = j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    } catch (std::exception const& e) {
        mExportError = std::string("导出失败：JSON 序列化出错：") + e.what();
        warn(mExportError);
        return false;
    } catch (...) {
        mExportError = "导出失败：JSON 序列化出错";
        warn(mExportError);
        return false;
    }

    auto const dir = snippetsDir();
    if (dir.empty()) {
        mExportError = "导出失败：无法定位模组目录";
        warn(mExportError);
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        mExportError = "导出失败：无法创建 snippets 目录（" + ec.message() + "）";
        warn(mExportError);
        return false;
    }
    std::filesystem::path const file = dir / utf8ToPath(stem + ".json");
    {
        std::ofstream ofs(file, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            mExportError = "导出失败：无法写入文件 " + stem + ".json";
            warn(mExportError);
            return false;
        }
        ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
        ofs.flush();
        if (!ofs) {
            mExportError = "导出失败：写入文件失败 " + stem + ".json";
            warn(mExportError);
            return false;
        }
    }

    scanSnippets();
    if (rootExport) {
        info("已导出根标签（Compound，无名称）→ snippets/" + stem + ".json；导入时需填写标签名");
    } else {
        info("已导出片段「" + name + "」（" + std::to_string(count) + " 个节点）→ snippets/" + stem + ".json");
    }
    return true;
}

bool NbtTreeView::doImportSnippet(SnippetEntry const& entry) {
    mImportError.clear();

    // 1) 重新读取并解析 JSON（保证读取的是磁盘上的最新内容）
    std::string text;
    std::string readErr;
    if (!readTextFile(entry.path, text, readErr)) {
        mImportError = "导入失败：读取片段文件失败（" + readErr + "）";
        warn(mImportError);
        return false;
    }
    std::string name;
    std::string desc;
    std::string snbt;
    std::string parseErr;
    bool rootFlag = false;
    if (!parseSnippetJson(text, entry.name, name, desc, snbt, rootFlag, parseErr)) {
        mImportError = "导入失败：" + parseErr;
        warn(mImportError);
        return false;
    }
    if (rootFlag || entry.root) {
        mImportError = "这是根标签片段（无名称 Compound）：请用「导入根标签…」按钮并填写标签名";
        warn(mImportError);
        return false;
    }

    // 2) SNBT -> CompoundTag
    auto parsed = CompoundTag::fromSnbt(snbt);
    if (!parsed) {
        mImportError = "导入失败：SNBT 解析失败";
        warn("导入失败：片段「" + name + "」的 SNBT 解析失败");
        return false;
    }

    // 3) 目标必须是 Compound
    std::string why;
    CompoundTag* target = pasteTarget(why);
    if (!target) {
        mImportError = "导入失败：目标不是 Compound（" + why + "）";
        warn(mImportError);
        return false;
    }

    // 4) 把片段里的每个子标签插入目标（覆盖同名 key）
    CompoundTag tag = std::move(*parsed);
    size_t      n   = 0;
    pushUndo("导入片段");
    for (auto& kv : tag.mTags) {
        (*target)[kv.first] = std::move(kv.second);
        ++n;
    }
    if (n == 0) popUndo();
    mBufs.clear();
    pruneSelection();
    markDirty();
    mImportError.clear();
    info("已导入片段「" + name + "」" + std::to_string(n) + " 个节点（Ctrl+Z 可撤销）");
    return true;
}

bool NbtTreeView::beginImportRoot(SnippetEntry const& entry) {
    mImportError.clear();
    auto parsed = CompoundTag::fromSnbt(entry.snbt);
    if (!parsed) {
        mImportError = "导入失败：根标签 SNBT 解析失败";
        return false;
    }
    std::string why;
    PasteDest   dest;
    if (!resolvePasteDest(mCtxPath, dest, why) || !dest.comp) {
        mImportError = "导入失败：目标不是 Compound（" + why + "）";
        return false;
    }
    mImportRootTag        = std::move(*parsed);
    mImportRootTarget     = dest.comp;
    mImportRootTargetDesc = dest.desc.empty() ? "根 Compound" : dest.desc;
    mImportRootName[0]    = 0;
    mImportRootError.clear();
    mImportRootFromSnippet = true;
    mRequestImportRootName = true;
    return true;
}

bool NbtTreeView::doImportRootNamed() {
    mImportRootError.clear();
    if (!mImportRootTarget) {
        mImportRootError = "导入失败：目标已失效，请关闭后重新导入";
        return false;
    }
    std::string const name = trimCopy(std::string(mImportRootName));
    if (name.empty()) {
        mImportRootError = "标签名不能为空（根 Compound 没有名称，导入时必须命名）";
        return false;
    }
    if (name.find('/') != std::string::npos) {
        mImportRootError = "标签名不能包含 /（会破坏树路径显示）";
        return false;
    }
    bool const existed = mImportRootTarget->mTags.find(name) != mImportRootTarget->mTags.end();
    pushUndo("导入根标签");
    (*mImportRootTarget)[name] = CompoundTagVariant(mImportRootTag);
    mBufs.clear();
    pruneSelection();
    markDirty();
    mImportRootTag    = CompoundTag{};
    mImportRootTarget = nullptr;
    mImportRootTargetDesc.clear();
    mImportRootError.clear();
    if (existed) info("已导入根标签为子标签「" + name + "」（覆盖同名旧值；Ctrl+Z 可撤销）");
    else info("已导入根标签为子标签「" + name + "」（Compound；Ctrl+Z 可撤销）");
    return true;
}

void NbtTreeView::scanSnippets() {
    mSnippets.clear();
    auto const dir = snippetsDir();
    if (dir.empty()) return;

    std::error_code ec;
    if (!std::filesystem::exists(dir, ec) || ec) return;
    if (!std::filesystem::is_directory(dir, ec) || ec) return;

    std::filesystem::directory_iterator it(dir, ec);
    if (ec) return;
    std::filesystem::directory_iterator const end;
    while (it != end) {
        auto const& de = *it;
        std::error_code ec2;
        if (de.is_regular_file(ec2) && !ec2) {
            auto const p = de.path();
            if (toLower(pathToUtf8(p.extension())) == ".json") {
                SnippetEntry e;
                e.path     = p;
                e.fileName = pathToUtf8(p.filename());
                e.name     = pathToUtf8(p.stem());

                std::string text;
                std::string readErr;
                if (!readTextFile(p, text, readErr)) {
                    e.error = readErr;
                } else {
                    std::string snbt;
                    std::string err;
                    std::string const fallbackName = e.name;
                    if (!parseSnippetJson(text, fallbackName, e.name, e.description, snbt, e.root, err)) {
                        e.error = err;
                    } else {
                        e.snbt = std::move(snbt);
                        auto const parsed = CompoundTag::fromSnbt(e.snbt);
                        if (!parsed) e.error = "SNBT 解析失败";
                    }
                }
                mSnippets.push_back(std::move(e));
            }
        }
        it.increment(ec);
        if (ec) break;
    }

    std::sort(mSnippets.begin(), mSnippets.end(), [](SnippetEntry const& a, SnippetEntry const& b) {
        std::string const an = toLower(a.name);
        std::string const bn = toLower(b.name);
        if (an != bn) return an < bn;
        return a.fileName < b.fileName;
    });
}

// ---------------------------------------------------------------------------
// 行命中判定 + 多选高亮
// ---------------------------------------------------------------------------

void NbtTreeView::drawRowSelection(std::string const& path) {
    ImVec2 const cur   = ImGui::GetCursorScreenPos();
    float const  avail = ImGui::GetContentRegionAvail().x;
    float const  h     = ImGui::GetFrameHeight() + 2.0f;
    ImVec2 const rmin(cur.x, cur.y);
    ImVec2 const rmax(cur.x + std::max(avail, 1.0f), cur.y + h);

    bool const hovered = mTreeHovered && ImGui::IsMouseHoveringRect(rmin, rmax);
    if (hovered) {
        bool const clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        if (clicked) {
            // 只有第一行处于命中状态时才响应右键按下（避免行高 +2 的重叠区域重复触发）
            if (!mRowHoveredThisFrame) {
                if (mSelected.find(path) == mSelected.end()) mSelected.clear();
                mSelected.insert(path);
                mRightDragActive = true;
                mCtxPath         = path;
            }
        } else if (mRightDragActive && ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            // 按住右键上下拖动经过的行全部加入选择（"刷选"）
            mSelected.insert(path);
        }
        mRowHoveredThisFrame = true;
    }

    if (mSelected.find(path) != mSelected.end()) {
        // 在行绘制前画半透明蓝色高亮背景
        ImGui::GetWindowDrawList()->AddRectFilled(rmin, rmax, UiTheme::getInstance().selectionRowColor(), 2.0f);
    }
}

// ---------------------------------------------------------------------------
// 绘制
// ---------------------------------------------------------------------------

void NbtTreeView::draw() {
    // 上一帧滚轮是否由“编辑中的数值框”接管：本帧树（平滑滚动 / 原生滚动）必须让位；本帧绘制数值框时会重新置位。
    // 注意要先保存上一帧值再清零，供后面的平滑滚动块与 EndChild 后的滚轮键释放使用。
    bool const wheelOverNumericPrev = mWheelOverNumeric;
    mWheelOverNumeric               = false;

    // 切换/清空 NBT 时关闭残留的上下文菜单与模态窗（它们都在调用方窗口的同一 ID 层级打开）
    if (mCloseModals) {
        mCloseModals     = false;
        mCtxPopupPending = false;
        mRightDragActive = false;
        if (ImGui::BeginPopup("##nbtCtx")) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("##nbtExport", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("##nbtImport", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("##nbtAddChild", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        mExportError.clear();
        mImportError.clear();
        mAddError.clear();
    }

    if (!mLoaded) {
        if (wheelOverNumericPrev) {
            // 数值框已不再绘制：释放上一帧认领的滚轮键，避免 ImGui 连续滚轮时保留旧 owner
            ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, ImGuiKeyOwner_NoOwner);
        }
        ImGui::TextUnformatted("NBT 未加载");
        return;
    }
    bool const searching = mSearch[0] != 0;

    // 提示：NBT 可能被游戏/其它操作改动，建议每次编辑前先重新读取，避免用旧数据覆盖
    char const* const kReadHint = "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改 / 写入。";
    char const* const kKeyHint  =
        "快捷键：Ctrl+Z 撤销 · Ctrl+Y / Ctrl+Shift+Z 重做 · Ctrl+C 复制 · Ctrl+X 剪切 · Ctrl+V 粘贴 · Delete 删除"
        "（先右键点选 / 按住右键拖动刷选节点；Ctrl+V 粘贴到当前右键目标：Compound 子项按同名覆盖，List 末尾追加元素）。"
        "数值框：点击进入编辑（框内有焦点）后滚轮加减（Shift 加速）；仅悬停不会改值；长按 - / + 连续加减，越按越快。"
        "标签旁的中文注解参考 Minecraft Wiki《基岩版存档格式》（实体 / 方块实体 / 物品格式）；悬停注解可看详细说明，可用工具栏「中文注解」开关。";
    if (hints::inlineDesc()) {
        ui::TextColored(UiTheme::getInstance().warnText(), "%s", kReadHint);
        ImVec4 const dis = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        ImGui::PushStyleColor(ImGuiCol_Text, dis);
        ImGui::TextWrapped("%s", kKeyHint);
        ImGui::PopStyleColor();
    }

    // ---- 工具栏（窄窗口自动换行）----
    ImGui::SetNextItemWidth(200.0f);
    ui::InputTextWithHint("##nbtSearch", "搜索节点...", mSearch, sizeof(mSearch));
    ImGui::SameLine();
    ui::Checkbox("十六进制", &mHex);
    ImGui::SameLine();
    {
        UiTheme& th = UiTheme::getInstance();
        bool     zh = th.settings().nbtZhAnnotations;
        if (ui::Checkbox("中文注解", &zh)) {
            th.settings().nbtZhAnnotations = zh;
            th.commit();
        }
        if (ImGui::IsItemHovered()) {
            hints::tooltip(
                "在标签旁显示中文注解（参考 Minecraft Wiki《基岩版存档格式》：实体 / 方块实体 / 物品格式）。\n"
                "悬停中文注解可查看详细说明；关闭后不显示注解，不影响编辑功能。"
            );
        }
    }
    ImGui::SameLine();
    if (ui::Button("展开全部")) mExpandRequest = 1;
    ImGui::SameLine();
    if (ui::Button("折叠全部")) mExpandRequest = -1;
    ImGui::SameLine();
    ImGui::BeginDisabled(mUndo.empty());
    if (ui::Button("撤销##nbtUndo")) doUndo();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        hints::tooltip(mUndo.empty() ? "没有可撤销的操作" : ("撤销：" + mUndo.back().label + "（Ctrl+Z）").c_str());
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(mRedo.empty());
    if (ui::Button("重做##nbtRedo")) doRedo();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        hints::tooltip(mRedo.empty() ? "没有可重做的操作" : ("重做：" + mRedo.back().label + "（Ctrl+Y / Ctrl+Shift+Z）").c_str());
    }
    if (UiTheme::getInstance().compactHints()) {
        ImGui::SameLine();
        hints::hintIcon((std::string(kReadHint) + "\n\n" + kKeyHint).c_str(), "##nbtReadHint");
    }
    if (mDirty) {
        ImGui::SameLine();
        ImVec4 c = UiTheme::getInstance().warnText();
        if (UiTheme::getInstance().animBlink()) {
            // 未写入提示闪烁（界面动画开启时）
            c.w = 0.55f + 0.45f * (0.5f + 0.5f * std::sin(UiTheme::getInstance().time() * 4.0f));
        }
        ui::TextColored(c, "已修改（未写入）");
    }
    if (!mSelected.empty()) {
        ImGui::SameLine();
        ui::TextDisabled("已选 %zu 项（右键菜单 / 快捷键）", mSelected.size());
    }
    // 工具栏下方状态行：警告=红，成功=绿
    if (!mStatus.empty()) {
        ImGui::TextColored(mStatusError ? UiTheme::getInstance().errText() : UiTheme::getInstance().okText(), "%s", mStatus.c_str());
    }
    ImGui::Separator();

    // ---- 平滑滚动（设置：界面动画 → NBT 树平滑滚动）：滚轮缓动到目标位置 ----
    // SetScrollY 在下一帧才生效；这里用 SetNextWindowScroll 在 BeginChild 前指定本帧位置，
    // 避免 ImGui 先把滚轮量硬跳一帧、再被缓动拉回。
    bool  smoothScroll    = UiTheme::getInstance().animScroll();
    bool  applyNextScroll = false;
    {
        ImGuiIO& io = ImGui::GetIO();
        // 滚轮归数值框（上一帧正在编辑的数值框）：本帧树不能跟着滚，
        // 若上一帧还有残余平滑缓动，也一并中止，保持当前滚动位置。
        bool const wheelOnNumeric = wheelOverNumericPrev && io.MouseWheel != 0.0f;
        bool const wheelNow = smoothScroll && mTreeHovered && io.MouseWheel != 0.0f && !io.WantTextInput
                           && !wheelOnNumeric && !hasPopupAboveCurrentBegin() && !suggest::overlayConsumesWheel() && !enchsuggest::overlayConsumesWheel();
        if (smoothScroll) {
            if (wheelOnNumeric) {
                mScrollActive = false; // 数值框接管滚轮：树停在当前位置
            } else if (wheelNow) {
                if (!mScrollActive) {
                    mScrollActive = true;
                    mScrollShown  = mLastScroll;
                    mScrollTarget = mLastScroll;
                }
                mScrollTarget = std::clamp(mScrollTarget - io.MouseWheel * (ImGui::GetFontSize() * 3.0f), 0.0f, mLastScrollMax);
            } else if (mScrollActive && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                // 按住左键（拖滚动条 / 点节点 / 展开折叠）：让位给原生滚动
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

    // ---- 树 ----
    ImGui::BeginChild("nbtTree", ImVec2(0, 0), ImGuiChildFlags_Borders);
    mTreeHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
                && !hasPopupAboveCurrentBegin();
    mRowHoveredThisFrame = false;
    {
        // 记录本帧实际滚动位置（下一帧缓动基准）；未在缓动时跟随 ImGui 原生滚动
        float const actual = ImGui::GetScrollY();
        mLastScroll        = actual;
        if (!smoothScroll || (!mScrollActive && !applyNextScroll)) {
            mScrollShown = mScrollTarget = actual;
        }
    }
    if (mRightDragActive && !ImGui::IsMouseDown(ImGuiMouseButton_Right)
        && !ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        mRightDragActive = false; // 丢失了松开事件（如失焦）
    }

    drawRootRow();

    // 空白处右键：清空选择，上下文目标=根；从空白处开始按住右键拖动同样可以刷选
    if (mTreeHovered && !mRowHoveredThisFrame && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        mSelected.clear();
        mCtxPath.clear();
        mRightDragActive = true;
    }
    // 右键松开：弹出上下文菜单
    if (mRightDragActive && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        mRightDragActive = false;
        mCtxPopupPending = true;
    }
    mLastScrollMax = std::max(0.0f, ImGui::GetScrollMaxY());
    ImGui::EndChild();

    // 上一帧数值框认领了滚轮、本帧不再认领：主动释放滚轮键归属。
    // ImGui 1.91 的滚轮键只有“事件帧”才算按下；连续滚轮时若无人重新认领，旧 owner 会一直保留，
    // 导致关闭平滑滚动后树无法原生滚动。放在 EndChild 之后、弹窗绘制之前，避免清掉弹窗内控件的认领。
    if (wheelOverNumericPrev && !mWheelOverNumeric) {
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, ImGuiKeyOwner_NoOwner);
    }

    // ---- 上下文菜单 ----
    if (mCtxPopupPending) {
        mCtxPopupPending = false;
        ImGui::OpenPopup("##nbtCtx");
    }
    if (ImGui::BeginPopup("##nbtCtx")) {
        if (ImGui::MenuItem("复制", "Ctrl+C")) doCopy();
        if (ImGui::MenuItem("剪切", "Ctrl+X")) doCut();
        if (ImGui::MenuItem("删除", "Delete")) doDelete();
        if (ImGui::MenuItem("粘贴", "Ctrl+V")) doPaste();
        if (ImGui::MenuItem("替换")) doReplace();
        ImGui::Separator();
        if (ImGui::MenuItem("添加子标签…")) mRequestAddChildModal = true;
        if (mCtxPath.empty() && ImGui::MenuItem("导出根标签为片段…")) {
            mSelected.clear();
            mSelected.insert("");
            mCtxPath.clear();
            mRequestExportModal = true;
        }
        if (ImGui::MenuItem("导出为片段…")) mRequestExportModal = true;
        if (ImGui::MenuItem("导入片段…")) mRequestImportModal = true;
        if (ImGui::MenuItem("撤销", "Ctrl+Z", false, !mUndo.empty())) doUndo();
        if (ImGui::MenuItem("重做", "Ctrl+Y", false, !mRedo.empty())) doRedo();
        ImGui::EndPopup();
    }

    // ---- 打开模态窗的请求（在上下文菜单关闭后于同一 ID 层级 OpenPopup） ----
    if (mRequestExportModal) {
        mRequestExportModal = false;
        if (mSelected.empty()) {
            warn("导出失败：没有选中节点");
        } else {
            openExportModal();
        }
    }
    if (mRequestImportModal) {
        mRequestImportModal = false;
        std::string why;
        if (!pasteTarget(why)) {
            warn("导入失败：目标不是 Compound（" + why + "）");
        } else {
            mImportError.clear();
            scanSnippets();
            ImGui::OpenPopup("##nbtImport");
        }
    }
    if (mRequestAddChildModal) {
        mRequestAddChildModal = false;
        if (prepareAddChildTarget()) {
            mAddError.clear();
            mAddName[0]  = 0;
            mAddValue[0] = 0;
            ImGui::OpenPopup("##nbtAddChild");
        }
    }

    // ---- 添加子标签… 模态窗 ----
    if (ImGui::BeginPopupModal("##nbtAddChild", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("添加子标签（标签值添加后仍可在树里修改）");
        ImGui::Separator();
        ImGui::TextDisabled("目标：%s%s", mAddTargetDesc.c_str(), mAddTargetIsList ? "（向列表末尾追加元素）" : "");
        ImGui::SetNextItemWidth(260.0f);
        ImGui::Combo("种类", &mAddTypeIdx, kAddChildTypeNames, kAddChildTypeCount);
        if (!mAddTargetIsList) {
            ImGui::SetNextItemWidth(360.0f);
            ImGui::InputText("名称", mAddName, sizeof(mAddName));
        } else {
            ImGui::TextDisabled("（列表元素没有名称）");
        }
        ImGui::SetNextItemWidth(360.0f);
        bool enter = ImGui::InputText("值", mAddValue, sizeof(mAddValue), ImGuiInputTextFlags_EnterReturnsTrue);
        Tag::Type const selType = kAddChildTypes[std::clamp(mAddTypeIdx, 0, kAddChildTypeCount - 1)];
        if (selType == Tag::List) {
            ImGui::TextDisabled("值填 SNBT 列表，如 [1, 2, 3]；留空 = 空列表");
        } else if (selType == Tag::Compound) {
            ImGui::TextDisabled("值填 SNBT 复合标签，如 {a: 1, b: \"x\"}；留空 = 空 Compound");
        } else if (selType == Tag::String) {
            ImGui::TextDisabled("值按纯文本保存（不做 SNBT 转义）");
        } else {
            ImGui::TextDisabled("值填数字，如 5、-3、0x1F");
        }
        if (!mAddError.empty()) {
            ImGui::TextColored(UiTheme::getInstance().errText(), "%s", mAddError.c_str());
        }
        if (ImGui::Button("添加") || enter) {
            if (doAddChild()) {
                mAddError.clear();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("取消")) {
            mAddError.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // ---- 导出为片段… 模态窗 ----
    if (ImGui::BeginPopupModal("##nbtExport", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (mExportRootMode) {
            ImGui::TextUnformatted("导出根标签（把整个根 Compound 保存为片段 JSON）");
            ImGui::TextDisabled("根标签没有名称：导入时会要求你填写一个标签名，作为子标签插入目标 Compound。");
        } else {
            ImGui::TextUnformatted("导出为片段（把选中节点写成一个 CompoundTag 并保存为 JSON）");
        }
        ImGui::Separator();
        ImGui::SetNextItemWidth(380.0f);
        ImGui::InputText("名称", mExportName, sizeof(mExportName));
        ImGui::SetNextItemWidth(380.0f);
        ImGui::InputText("说明", mExportDesc, sizeof(mExportDesc));
        ImGui::TextDisabled("保存到 mods/BediEditor/snippets/<安全文件名>.json");
        if (!mExportError.empty()) {
            ImGui::TextColored(UiTheme::getInstance().errText(), "%s", mExportError.c_str());
        }
        if (ImGui::Button("导出")) {
            if (doExportSnippet()) {
                mExportError.clear();
                mExportRootMode = false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("取消")) {
            mExportError.clear();
            mExportRootMode = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // ---- 导入片段… 模态窗 ----
    bool importModalOpenThisFrame = false;
    if (ImGui::BeginPopupModal("##nbtImport", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        importModalOpenThisFrame = true;
        ImGui::TextUnformatted("导入片段（把片段中的子标签插入上下文目标 Compound，覆盖同名 key）");
        ImGui::TextDisabled("目标：%s", mCtxPath.empty() ? "根 Compound" : mCtxPath.c_str());
        ImGui::Separator();

        bool closeAfter = false;
        ImGui::BeginChild("##snippetList", ImVec2(620.0f, 300.0f), ImGuiChildFlags_Borders);
        if (mSnippets.empty()) {
            ImGui::TextDisabled("（snippets 目录下没有 *.json 片段文件）");
        } else {
            for (size_t i = 0; i < mSnippets.size(); ++i) {
                auto const& s = mSnippets[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TextUnformatted(s.name.c_str());
                if (!s.description.empty()) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("— %s", utf8Truncate(s.description, 80).c_str());
                }
                if (!s.error.empty()) {
                    ImGui::TextColored(UiTheme::getInstance().errText(), "格式错误：%s", s.error.c_str());
                } else {
                    if (s.root) {
                        ImGui::TextColored(UiTheme::getInstance().warnText(), "根标签（无名称 Compound）— 导入时需填写标签名");
                    }
                    ImGui::TextDisabled("%s", utf8Truncate(s.snbt, 180).c_str());
                }
                if (!s.error.empty() || !s.root) {
                    if (ImGui::SmallButton("导入")) {
                        if (doImportSnippet(s)) closeAfter = true;
                    }
                } else {
                    if (ImGui::SmallButton("导入根标签…")) {
                        if (beginImportRoot(s)) closeAfter = true;
                    }
                }
                ImGui::PopID();
                ImGui::Separator();
            }
        }
        ImGui::EndChild();

        if (!mImportError.empty()) {
            ImGui::TextColored(UiTheme::getInstance().errText(), "%s", mImportError.c_str());
        }
        if (ImGui::Button("关闭")) {
            mImportError.clear();
            closeAfter = true;
        }
        if (closeAfter) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // ---- 导入根标签：填写标签名 模态窗 ----
    if (mRequestImportRootName && !importModalOpenThisFrame) {
        mRequestImportRootName = false;
        mImportRootError.clear();
        ImGui::OpenPopup("##nbtImportRootName");
    }
    if (ImGui::BeginPopupModal("##nbtImportRootName", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("导入根标签（Compound，无名称）");
        ImGui::TextDisabled("根标签本身没有名称；请填写要作为子标签插入的标签名。");
        ImGui::Separator();
        ImGui::TextDisabled("目标：%s（覆盖同名 key）", mImportRootTargetDesc.empty() ? "根 Compound" : mImportRootTargetDesc.c_str());
        ImGui::SetNextItemWidth(320.0f);
        bool enter = ImGui::InputText("标签名", mImportRootName, sizeof(mImportRootName), ImGuiInputTextFlags_EnterReturnsTrue);
        if (!mImportRootError.empty()) {
            ImGui::TextColored(UiTheme::getInstance().errText(), "%s", mImportRootError.c_str());
        }
        if (ImGui::Button("导入") || enter) {
            if (doImportRootNamed()) ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("取消")) {
            mImportRootError.clear();
            mImportRootTag    = CompoundTag{};
            mImportRootTarget = nullptr;
            mImportRootTargetDesc.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // ---- 物品栏 / 末影箱快捷编辑器（模态窗；点击 Inventory / EnderChestInventory 旁按钮打开）----
    if (!mEmbedded) {
        inv::draw(
            [this](char const* label) { pushUndo(label && *label ? label : "物品栏编辑"); },
            [this]() {
                mBufs.clear();
                pruneSelection();
                markDirty();
            }
        );
    }

    mExpandRequest = 0;

    // ---- 键盘快捷键（编辑器面板聚焦、未在输入文本、无弹窗时生效）----
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) handleShortcuts();
}

void NbtTreeView::handleShortcuts() {
    if (!mLoaded) return;
    ImGuiIO const& io = ImGui::GetIO();
    if (io.WantTextInput || hasPopupAboveCurrentBegin()) return;

    if (!io.KeyCtrl && !io.KeyShift && !io.KeyAlt) {
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            doDelete();
            return;
        }
    }
    if (io.KeyCtrl && !io.KeyAlt) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (io.KeyShift) doRedo();
            else doUndo();
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            doRedo();
            return;
        }
        if (!io.KeyShift) {
            if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
                doCopy();
                return;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_X, false)) {
                doCut();
                return;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
                doPasteKeyboard();
                return;
            }
        }
    }
}

void NbtTreeView::drawZhAnnotation(std::string const& name, std::string const& path, nbtzh::NodeKind kind) {
    if (!UiTheme::getInstance().settings().nbtZhAnnotations) return;
    auto const info = nbtzh::lookup(path, name, kind);
    if (!info.shortZh || !*info.shortZh) return;
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextDisabled("%s", info.shortZh);
    if (ImGui::IsItemHovered()) {
        std::string tip = info.detail ? info.detail : "";
        if (!tip.empty()) tip += "\n\n";
        tip += "参考：Minecraft Wiki《基岩版存档格式》（实体 / 方块实体 / 物品格式）";
        hints::tooltip(tip.c_str());
    }
}

void NbtTreeView::drawRootRow() {
    bool const searching = mSearch[0] != 0;
    ImGui::PushID("##nbtRootRow");
    drawRowSelection("");
    if (searching || mExpandRequest == 1) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
    if (mExpandRequest == -1) ImGui::SetNextItemOpen(false, ImGuiCond_Always);
    bool open = ImGui::TreeNodeEx("##root", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen);
    ImGui::SameLine(0.0f, 2.0f);
    drawBadge(Tag::Compound);
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::Text("根标签  {%zu}", mRoot.size());
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextDisabled("(Compound，无名称)");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        hints::tooltip(
            "根标签：当前 NBT 最外层 Compound，本身没有标签名。\n"
            "右键根标签可导出为片段（保存整个根 Compound）；导入这种无名称的根片段时需要填写一个标签名，"
            "导入后会作为子标签插入当前目标 Compound（默认根 Compound）。"
        );
    }
    if (open) {
        if (mRoot.mTags.empty()) {
            ImGui::TextDisabled(searching ? "（无匹配节点）" : "（空 Compound）");
        } else {
            for (auto& kv : mRoot.mTags) {
                if (searching && !matches(kv.first, kv.second)) continue;
                drawNode(kv.first, kv.second, kv.first);
            }
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void NbtTreeView::drawNode(std::string const& name, CompoundTagVariant& var, std::string const& path) {
    bool searching = mSearch[0] != 0;
    if (searching && !matches(name, var)) return;

    ImGui::PushID(path.c_str());

    // 本行命中判定 + 选中高亮必须在绘制本行、递归绘制子节点之前完成
    drawRowSelection(path);

    switch (var.getId()) {
    case Tag::Compound: {
        auto& tag = var.get<CompoundTag>();
        if (searching || mExpandRequest == 1) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        if (mExpandRequest == -1) ImGui::SetNextItemOpen(false, ImGuiCond_Always);
        bool open = ImGui::TreeNodeEx("##node", ImGuiTreeNodeFlags_SpanAvailWidth);
        ImGui::SameLine(0.0f, 2.0f);
        drawBadge(Tag::Compound);
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::Text("%s  {%zu}", name.c_str(), tag.size());
        drawZhAnnotation(name, path, nbtzh::NodeKind::Compound);
        if (open) {
            for (auto& kv : tag.mTags) {
                if (searching && !matches(kv.first, kv.second)) continue;
                drawNode(kv.first, kv.second, path + "/" + kv.first);
            }
            ImGui::TreePop();
        }
        break;
    }
    case Tag::List: {
        auto& list = var.get<ListTag>();
        if (searching || mExpandRequest == 1) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        if (mExpandRequest == -1) ImGui::SetNextItemOpen(false, ImGuiCond_Always);
        // Inventory / EnderChestInventory 行带“打开物品栏/末影箱”按钮：AllowOverlap 让行内的按钮能收到点击
        bool const isInvNode = (name == "Inventory" || name == "EnderChestInventory");
        // 行内按钮靠 AllowOverlap 命中（按钮在行内右侧；点击按钮不会展开/折叠行）；其余节点整行可点展开
        ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_SpanAvailWidth;
        if (isInvNode) nodeFlags |= ImGuiTreeNodeFlags_AllowOverlap;
        bool open = ImGui::TreeNodeEx("##node", nodeFlags);
        ImGui::SameLine(0.0f, 2.0f);
        drawBadge(Tag::List);
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::Text("%s  [%zu]", name.c_str(), list.size());
        drawZhAnnotation(name, path, nbtzh::NodeKind::List);
        // Inventory / EnderChestInventory：打开游戏风格物品栏 / 末影箱快捷编辑器
        {
            bool const isInv = (name == "Inventory");
            bool const isEch = (name == "EnderChestInventory");
            // 列表元素内的节点在 drawListElements 里是临时拷贝，&list 会在本帧结束失效：不提供按钮
            bool inListElem = false;
            for (size_t a = 0, b = 0; a < path.size(); a = b + 1) {
                b = path.find('/', a);
                if (b == std::string::npos) b = path.size();
                if (b > a && std::all_of(path.begin() + static_cast<std::ptrdiff_t>(a), path.begin() + static_cast<std::ptrdiff_t>(b), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
                    inListElem = true;
                    break;
                }
            }
            if ((isInv || isEch) && !mEmbedded && !inListElem) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::SetNextItemAllowOverlap();
                if (ImGui::SmallButton(isInv ? "打开物品栏##invOpen" : "打开末影箱##invOpen")) {
                    inv::open(path, isInv ? inv::Kind::Inventory : inv::Kind::EnderChest, &list);
                }
                if (ImGui::IsItemHovered()) {
                    hints::tooltip(
                        "打开游戏风格物品栏界面：物品图标 / 槽位 / 中文名 / 数量 / Damage / tag 编辑；"
                        "左下角显示 Slot 值，左键选中格子后编辑；修改只写入内存 NBT，仍需点「写入 NBT」才会作用于世界。"
                    );
                }
            }
        }
        if (open) {
            drawListElements(var, path);
            ImGui::TreePop();
        }
        break;
    }
    default:
        drawLeaf(name, var, path);
        break;
    }

    ImGui::PopID();
}

void NbtTreeView::drawListElements(CompoundTagVariant& var, std::string const& path) {
    auto& list = var.get<ListTag>();
    for (size_t i = 0; i < list.size(); ++i) {
        if (!list[i]) continue;
        CompoundTagVariant elem{list[i]}; // 拷贝快照；改动后写回
        uint64_t          before = mDirtyGen;
        drawNode("#" + std::to_string(i), elem, path + "/" + std::to_string(i));
        if (mDirtyGen != before) {
            list[i] = std::move(elem);
        }
    }
}

namespace {

// 行内输入框自适应宽度：取“当前文本”与“最小示例文本”的较宽者，再加内边距与光标余量；
// 随字号缩放，并限制在可用宽度内（避免大字号 / 长数值 / 深缩进时被裁切）。
float fitInputWidth(std::string const& text, std::string const& minSample, float maxAvail) {
    float const fsz   = ImGui::GetFontSize();
    float const pad   = fsz * 0.80f + 14.0f; // 光标 / 水平滚动 + 内边距余量
    float const wText = ImGui::CalcTextSize(text.c_str()).x;
    float const wMin  = std::max(ImGui::CalcTextSize(minSample.c_str()).x, fsz * 2.8f);
    float       w     = std::max(wText, wMin) + pad;
    w                 = std::max(w, fsz * 3.2f);
    if (maxAvail > 0.0f) w = std::min(w, std::max(fsz * 3.2f, maxAvail));
    return std::floor(w);
}

std::string fmtNum(double v, int prec) {
    char b[64];
    std::snprintf(b, sizeof(b), "%.*f", prec, v);
    return std::string(b);
}

// ---- 步进按钮长按连发 / 数值边界辅助 ----

// 长按 -/+ 的连发状态：整棵 NBT 树共用一份（同一时刻只可能有一个按钮被按住）。
// 按下当帧立即走一步并入撤销栈；之后按“按住时长”加速连发（间隔 0.11s→0.025s，单步 1→2→3→5→10 倍基础步长），
// 连发不再入撤销栈；松开 / 失焦立即停止。
struct StepperHoldState {
    ImGuiID id     = 0;    // 当前按住的按钮 ID
    float   held   = 0.0f; // 已按住时长（秒）
    float   next   = 0.0f; // 下一次连发的触发时刻（秒）
    bool    active = false;
};

constexpr float kStepperHoldDelay       = 0.35f;  // 首次连发前等待（秒）
constexpr float kStepperHoldIntervalMax = 0.11f;  // 初始连发间隔（秒）
constexpr float kStepperHoldIntervalMin = 0.025f; // 最快连发间隔（秒）

// 连发单步倍率：按住越久单步越大（1 → 2 → 3 → 5 → 10 倍基础步长；浮点基础步长 0.1）
int stepperHoldSteps(float held) {
    if (held >= 2.8f) return 10;
    if (held >= 2.2f) return 5;
    if (held >= 1.6f) return 3;
    if (held >= 1.0f) return 2;
    return 1;
}

// 连发间隔：随按住时间从 0.11s 线性缩短到 0.025s
float stepperHoldInterval(float held) {
    return std::clamp(
        kStepperHoldIntervalMax - (held - kStepperHoldDelay) * 0.035f,
        kStepperHoldIntervalMin,
        kStepperHoldIntervalMax
    );
}

// Int64 饱和加减：避免在类型边界处有符号溢出（长按 / 滚轮到达边界时钳制）
int64 addInt64Saturated(int64 v, long long delta) {
    if (delta > 0) {
        if (v > INT64_MAX - delta) return INT64_MAX;
    } else if (delta < 0) {
        if (v < INT64_MIN - delta) return INT64_MIN;
    }
    return static_cast<int64>(v + delta);
}

} // namespace

namespace {
// 解析十进制整数（允许首尾空白；失败返回 false）；用于魔咒 id 文本输入失焦提交
bool parseDecimalInt(char const* text, int& out) {
    if (!text) return false;
    while (*text == ' ' || *text == '\t') ++text;
    if (!*text) return false;
    char* end = nullptr;
    long  v   = std::strtol(text, &end, 10);
    if (!end || end == text) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return false;
    if (v < -2147483647L - 1L || v > 2147483647L) return false;
    out = static_cast<int>(v);
    return true;
}
} // namespace

void NbtTreeView::drawLeaf(std::string const& name, CompoundTagVariant& var, std::string const& path) {
    ImGui::AlignTextToFramePadding();
    drawBadge(var.getId());
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextUnformatted(name.c_str());
    drawZhAnnotation(name, path, nbtzh::NodeKind::Leaf);
    ImGui::SameLine(0.0f, 12.0f);

    // 行内输入框宽度自适应：按当前值 + 最小示例宽度估算（随字号缩放），保证数值/文本不被裁切；
    // 步进按钮改为自绘（- / +），不再占用 ImGui 内置步进按钮的宽度（内置会把 SetNextItemWidth 分走约 2 个字号宽）。
    float const frameH   = ImGui::GetFrameHeight();
    float const availW   = std::max(0.0f, ImGui::GetContentRegionAvail().x);
    float const stepW    = frameH * 2.0f + 8.0f;
    float const numMaxW  = std::max(0.0f, availW - stepW - 6.0f);
    float const plainMaxW = std::max(0.0f, availW - 6.0f);

    // 长按 -/+ 的连发状态：整棵 NBT 树共用一份（同一时刻只可能有一个按钮被按住）
    static StepperHoldState sStepperHold;

    // 自绘步进按钮：按下当帧立即走一步并入撤销栈，之后长按连发（越按越快，连发不再入撤销栈）。
    // 注意：ImGui::Button 只在“松开”时返回 true，因此这里不用返回值驱动加减，而是按
    // IsItemActivated() / IsItemActive() 处理；同时兼顾“按下并在同一帧内松开”的快速点击
    // （此时 IsItemActivated() 已为 false，只能靠 Button 返回值补做一次单击）。
    auto drawStepper = [&](auto&& apply) {
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::PushID("##nbtStep");
        bool const    decPressed   = ImGui::Button("-", ImVec2(frameH, 0.0f));
        bool const    decHovered   = ImGui::IsItemHovered();
        ImGuiID const decId        = ImGui::GetItemID();
        bool const    decActivated = ImGui::IsItemActivated();
        bool const    decActive    = ImGui::IsItemActive();
        ImGui::SameLine(0.0f, 2.0f);
        bool const    incPressed   = ImGui::Button("+", ImVec2(frameH, 0.0f));
        bool const    incHovered   = ImGui::IsItemHovered();
        ImGuiID const incId        = ImGui::GetItemID();
        bool const    incActivated = ImGui::IsItemActivated();
        bool const    incActive    = ImGui::IsItemActive();
        ImGui::PopID();

        // 单个按钮：按下首步 / 按住连发 / 松开停止。长按连发不产生新的撤销快照。
        auto runButton = [&](int dir, ImGuiID id, bool pressed, bool activated, bool activeNow) {
            if (activated) {
                // 首次按下：立即走一步并入撤销栈（一次按住只入一次），启动连发计时
                sStepperHold.id     = id;
                sStepperHold.active = true;
                sStepperHold.held   = 0.0f;
                sStepperHold.next   = kStepperHoldDelay;
                pushUndo("行内编辑");
                mPendingEditSnapshot = false;
                apply(dir, 1);
                markDirty();
                return;
            }
            if (sStepperHold.active && sStepperHold.id == id) {
                if (activeNow) {
                    sStepperHold.held += ImGui::GetIO().DeltaTime;
                    if (sStepperHold.held >= sStepperHold.next) {
                        int const steps = stepperHoldSteps(sStepperHold.held);
                        sStepperHold.next = sStepperHold.held + stepperHoldInterval(sStepperHold.held);
                        apply(dir, steps);
                        markDirty();
                    }
                } else {
                    // 松开 / 失焦 / 行被删：立即停止；正常松开时 Button 也会返回 true，这里不再补一步
                    sStepperHold.active = false;
                }
                return;
            }
            if (pressed) {
                // 同一帧内按下并松开（快速点击）：Button 只在松开时返回 true，此时 IsItemActivated() 已为 false，
                // 补做一次单击，避免丢失点击。
                if (sStepperHold.active) sStepperHold.active = false; // 清理不属于本按钮的陈旧状态
                pushUndo("行内编辑");
                mPendingEditSnapshot = false;
                apply(dir, 1);
                markDirty();
                return;
            }
            if (activeNow) {
                // 兜底：按钮仍处于按住状态但连发状态丢失（如行暂时滚出视野 / 消失后重现），
                // 重新挂起计时；不重复入撤销栈。
                sStepperHold.id     = id;
                sStepperHold.active = true;
                sStepperHold.held   = 0.0f;
                sStepperHold.next   = kStepperHoldDelay;
            }
        };
        // 先处理“-”再处理“+”：新按下的按钮会重置旧的连发状态（同一时刻只有一个按钮处于激活态）
        runButton(-1, decId, decPressed, decActivated, decActive);
        runButton(+1, incId, incPressed, incActivated, incActive);

        if ((decHovered || incHovered) && !sStepperHold.active) {
            hints::tooltip("长按连续加减，越按越快；点击数字框进入编辑后，滚轮也可调值（Shift 加速）");
        }
    };

    // ---- 数值框滚轮 ----
    // 滚轮方向与归属：仅当数值框处于“编辑中”（鼠标点击进入、焦点在框内）时生效；仅悬停不改值，避免误改其它数值；
    // 弹窗打开时不抢滚轮。认领滚轮键（SetItemKeyOwner）让 ImGui 下一帧对子窗口的原生滚动跳过；平滑滚动则用 mWheelOverNumeric 让位。
    // 认领滚轮键（SetItemKeyOwner）让 ImGui 下一帧对子窗口的原生滚动跳过；平滑滚动则用 mWheelOverNumeric 让位。
    struct WheelHit {
        ImGuiID id      = 0;
        bool    active  = false;
        bool    hovered = false;
        int     dir     = 0; // +1 上滚 / -1 下滚 / 0 本帧无滚轮
    };
    auto hitWheel = [&]() -> WheelHit {
        WheelHit       h;
        ImGuiIO const& io = ImGui::GetIO();
        h.id      = ImGui::GetItemID();
        h.active  = ImGui::IsItemActive();
        h.hovered = ImGui::IsItemHovered();
        // 魔咒列表浮层悬停时让出滚轮，避免带动下层 NBT 树 / 数值框
        if (enchsuggest::overlayConsumesWheel()) {
            h.hovered = false;
            return h;
        }
        // 仅“点击进入编辑”后（InputText/InputScalar 处于活动状态）才允许滚轮调值；仅悬停不改值（防止滚动误改其它数值）
        if (!h.active) return h;
        if (hasPopupAboveCurrentBegin()) {
            h.hovered = false;
            return h;
        }
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        mWheelOverNumeric = true;
        if (io.MouseWheel != 0.0f) h.dir = (io.MouseWheel > 0.0f) ? 1 : -1;
        return h;
    };

    // 提交一次滚轮修改（仅当值确实变化时）：入一次撤销栈（每次滚轮一步）、标记脏。
    // 若该数值框正在编辑（InputInt / InputFloat / InputText 激活时以 ImGui 内部文本缓冲为准），
    // 改完绑定值后必须让 ImGui 下一帧从“按新值格式化后的用户缓冲”重载文本，
    // 否则旧文本会在下一帧覆盖新值，失焦时还会被写回旧值。ReloadUserBufAnd* 同时会让 ImGui
    // 重算内部撤销栈（InputTextReconcileUndoState），因此编辑框内 Ctrl+Z 仍然安全。
    // selectAll：数值框（InputScalar 激活时默认全选）滚动后保持全选，继续输入可直接替换；
    // 十六进制文本框则：有选区保留选区，否则光标移到末尾，避免文本变长后光标停在数字中间。
    auto commitWheel = [&](WheelHit const& wh, bool changed, bool selectAllOnReload, auto&& assign) {
        if (!changed) return;
        pushUndo("行内编辑");
        mPendingEditSnapshot = false;
        assign();
        markDirty();
        if (!wh.active) return; // 未激活：显示直接来自绑定值 / 用户缓冲，无需同步内部状态
        if (ImGuiInputTextState* st = ImGui::GetInputTextState(wh.id)) {
            if (selectAllOnReload) st->ReloadUserBufAndSelectAll();
            else if (st->HasSelection()) st->ReloadUserBufAndKeepSelection();
            else st->ReloadUserBufAndMoveToEnd();
        }
    };

    bool showNumericTip = false; // 数值框悬停提示（滚轮用法）：在本行绘制结束后统一显示

    switch (var.getId()) {
    case Tag::Byte: {
        auto& t = var.get<ByteTag>();
        if (mHex) {
            std::string const key = path + "#h";
            char              init[32];
            std::snprintf(init, sizeof(init), "%X", static_cast<unsigned>(static_cast<unsigned char>(t.data)));
            auto&       buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(fitInputWidth(std::string(buf.data()), "FF", plainMaxW));
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const done  = ImGui::IsItemDeactivatedAfterEdit();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<schar>(static_cast<signed char>(v & 0xFF));
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            // 滚轮：十六进制按无符号位宽回绕（普通 ±1，Shift ±0x10）
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                int const step = ImGui::GetIO().KeyShift ? 0x10 : 1;
                unsigned  u    = static_cast<unsigned char>(t.data);
                u              = (u + static_cast<unsigned>(wh.dir * step)) & 0xFFu;
                commitWheel(wh, true, false, [&] {
                    t.data = static_cast<schar>(static_cast<signed char>(u));
                    std::snprintf(buf.data(), buf.size(), "%X", u);
                });
            }
            if (done) eraseBuf(key); // 放在滚轮处理之后：done 时 buf 可能已被移除，不能再写
        } else {
            // Byte 一律按数字编辑（物品 Count 等字段不能用打勾表示）
            int v = static_cast<int>(t.data);
            ImGui::SetNextItemWidth(fitInputWidth(std::to_string(v), "-128", numMaxW));
            bool changed = ImGui::InputInt("##v", &v, 0, 0);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                t.data = static_cast<schar>(std::clamp(v, -128, 127));
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                int const delta = wh.dir * (ImGui::GetIO().KeyShift ? 10 : 1);
                int const oldV  = static_cast<int>(t.data);
                int const newV  = std::clamp(oldV + delta, -128, 127);
                commitWheel(wh, newV != oldV, true, [&] { t.data = static_cast<schar>(newV); });
            }
            drawStepper([&](int dir, int steps) {
                t.data = static_cast<schar>(std::clamp(static_cast<int>(t.data) + dir * steps, -128, 127));
            });
        }
        break;
    }
    case Tag::Short: {
        auto& t = var.get<ShortTag>();
        if (mHex) {
            std::string const key = path + "#h";
            char              init[32];
            std::snprintf(init, sizeof(init), "%X", static_cast<unsigned>(static_cast<unsigned short>(t.data)));
            auto&       buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(fitInputWidth(std::string(buf.data()), "FFFF", plainMaxW));
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const done  = ImGui::IsItemDeactivatedAfterEdit();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<short>(static_cast<unsigned short>(v & 0xFFFF));
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            // 滚轮：十六进制按无符号位宽回绕（普通 ±1，Shift ±0x10）
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                int const step = ImGui::GetIO().KeyShift ? 0x10 : 1;
                unsigned  u    = static_cast<unsigned short>(t.data);
                u              = (u + static_cast<unsigned>(wh.dir * step)) & 0xFFFFu;
                commitWheel(wh, true, false, [&] {
                    t.data = static_cast<short>(static_cast<unsigned short>(u));
                    std::snprintf(buf.data(), buf.size(), "%X", u);
                });
            }
            if (done) eraseBuf(key); // 放在滚轮处理之后：done 时 buf 可能已被移除，不能再写
        } else if (enchsuggest::isEnchantIdPath(path)) {
            // 魔咒 id（Short）：文本输入 + 魔咒列表浮层（参照 Wiki；可按数字 / 拼音首字母 / 全拼 / 标识符筛选）
            std::string const key = path + "#ench";
            char              init[24];
            std::snprintf(init, sizeof(init), "%d", static_cast<int>(t.data));
            auto& buf = bufFor(key, init, 64);
            ImGui::SetNextItemWidth(fitInputWidth(std::string(buf.data()), "39", numMaxW));
            enchsuggest::preInputKeys((path + "#es").c_str()); // 浮层打开时先认领 ↑↓/Tab/滚轮
            bool changed = ImGui::InputText("##v", buf.data(), buf.size());
            (void)changed;
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const deact = ImGui::IsItemDeactivated();
            enchsuggest::Result const es = enchsuggest::draw((path + "#es").c_str(), buf.data(), buf.size(), static_cast<int>(t.data));
            if (es.applied) {
                recordInlineUndo();
                t.data = static_cast<short>(std::clamp(es.value, -32768, 32767));
                markDirty();
                if (deact) {
                    eraseBuf(key);
                    mPendingEditSnapshot = false;
                }
            } else if (deact) {
                int  v  = 0;
                bool ok = parseDecimalInt(buf.data(), v);
                if (ok) {
                    int const nv = std::clamp(v, -32768, 32767);
                    if (nv != static_cast<int>(t.data)) {
                        recordInlineUndo();
                        t.data = static_cast<short>(nv);
                        markDirty();
                    }
                }
                eraseBuf(key);
                mPendingEditSnapshot = false;
            }
        } else {
            int v = static_cast<int>(t.data);
            ImGui::SetNextItemWidth(fitInputWidth(std::to_string(v), "-32768", numMaxW));
            bool changed = ImGui::InputInt("##v", &v, 0, 0);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                t.data = static_cast<short>(std::clamp(v, -32768, 32767));
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                int const delta = wh.dir * (ImGui::GetIO().KeyShift ? 10 : 1);
                int const oldV  = static_cast<int>(t.data);
                int const newV  = std::clamp(oldV + delta, -32768, 32767);
                commitWheel(wh, newV != oldV, true, [&] { t.data = static_cast<short>(newV); });
            }
            drawStepper([&](int dir, int steps) {
                t.data = static_cast<short>(std::clamp(static_cast<int>(t.data) + dir * steps, -32768, 32767));
            });
        }
        break;
    }
    case Tag::Int: {
        auto& t = var.get<IntTag>();
        if (mHex) {
            std::string const key = path + "#h";
            char              init[32];
            std::snprintf(init, sizeof(init), "%X", static_cast<unsigned>(t.data));
            auto&       buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(fitInputWidth(std::string(buf.data()), "FFFFFFFF", plainMaxW));
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const done  = ImGui::IsItemDeactivatedAfterEdit();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<int>(static_cast<unsigned>(v & 0xFFFFFFFFu));
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            // 滚轮：十六进制按 32 位无符号回绕（普通 ±1，Shift ±0x10）
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                int const step = ImGui::GetIO().KeyShift ? 0x10 : 1;
                unsigned  u    = static_cast<unsigned>(t.data);
                u              = u + static_cast<unsigned>(wh.dir * step); // 32 位无符号回绕
                commitWheel(wh, true, false, [&] {
                    t.data = static_cast<int>(u);
                    std::snprintf(buf.data(), buf.size(), "%X", u);
                });
            }
            if (done) eraseBuf(key); // 放在滚轮处理之后：done 时 buf 可能已被移除，不能再写
        } else if (enchsuggest::isEnchantIdPath(path)) {
            std::string const key = path + "#ench";
            char              init[24];
            std::snprintf(init, sizeof(init), "%d", t.data);
            auto& buf = bufFor(key, init, 64);
            ImGui::SetNextItemWidth(fitInputWidth(std::string(buf.data()), "39", numMaxW));
            enchsuggest::preInputKeys((path + "#es").c_str()); // 浮层打开时先认领 ↑↓/Tab/滚轮
            bool changed = ImGui::InputText("##v", buf.data(), buf.size());
            (void)changed;
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const deact = ImGui::IsItemDeactivated();
            enchsuggest::Result const es = enchsuggest::draw((path + "#es").c_str(), buf.data(), buf.size(), t.data);
            if (es.applied) {
                recordInlineUndo();
                t.data = es.value;
                markDirty();
                if (deact) {
                    eraseBuf(key);
                    mPendingEditSnapshot = false;
                }
            } else if (deact) {
                int  v  = 0;
                bool ok = parseDecimalInt(buf.data(), v);
                if (ok && v != t.data) {
                    recordInlineUndo();
                    t.data = v;
                    markDirty();
                }
                eraseBuf(key);
                mPendingEditSnapshot = false;
            }
        } else {
            ImGui::SetNextItemWidth(fitInputWidth(std::to_string(t.data), "-99999999", numMaxW));
            int          v       = t.data;
            bool         changed = ImGui::InputInt("##v", &v, 0, 0);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                t.data = v;
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                long long const delta = static_cast<long long>(wh.dir) * (ImGui::GetIO().KeyShift ? 10 : 1);
                long long const oldV  = static_cast<long long>(t.data);
                long long const newV  = std::clamp<long long>(oldV + delta, INT_MIN, INT_MAX);
                commitWheel(wh, newV != oldV, true, [&] { t.data = static_cast<int>(newV); });
            }
            drawStepper([&](int dir, int steps) {
                long long nv = static_cast<long long>(t.data) + static_cast<long long>(dir) * steps;
                t.data       = static_cast<int>(std::clamp<long long>(nv, INT_MIN, INT_MAX));
            });
        }
        break;
    }
    case Tag::Int64: {
        auto& t = var.get<Int64Tag>();
        if (mHex) {
            std::string const key = path + "#h";
            char              init[32];
            std::snprintf(init, sizeof(init), "%llX", static_cast<unsigned long long>(t.data));
            auto&       buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(fitInputWidth(std::string(buf.data()), "00000000", plainMaxW));
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const done  = ImGui::IsItemDeactivatedAfterEdit();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<int64>(v);
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            // 滚轮：十六进制按 64 位无符号回绕（普通 ±1，Shift ±0x10）
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                int const          step = ImGui::GetIO().KeyShift ? 0x10 : 1;
                unsigned long long u    = static_cast<unsigned long long>(t.data);
                u += static_cast<unsigned long long>(wh.dir * step); // 64 位无符号回绕
                commitWheel(wh, true, false, [&] {
                    t.data = static_cast<int64>(u);
                    std::snprintf(buf.data(), buf.size(), "%llX", u);
                });
            }
            if (done) eraseBuf(key); // 放在滚轮处理之后：done 时 buf 可能已被移除，不能再写
        } else {
            ImGui::SetNextItemWidth(fitInputWidth(std::to_string(static_cast<long long>(t.data)), "-9999999999", numMaxW));
            int64        v       = t.data;
            bool         changed = ImGui::InputScalar("##v", ImGuiDataType_S64, &v);
            if (ImGui::IsItemActivated()) noteInlineActivated();
            bool const deact = ImGui::IsItemDeactivated();
            if (changed) {
                recordInlineUndo();
                t.data = v;
                markDirty();
            }
            if (deact) mPendingEditSnapshot = false;
            WheelHit const wh = hitWheel();
            showNumericTip     = wh.hovered && !wh.active;
            if (wh.dir != 0) {
                long long const delta = static_cast<long long>(wh.dir) * (ImGui::GetIO().KeyShift ? 10 : 1);
                int64 const     oldV  = t.data;
                int64 const     newV  = addInt64Saturated(oldV, delta);
                commitWheel(wh, newV != oldV, true, [&] { t.data = newV; });
            }
            // 长整型同样提供 -/+ 步进（按住连发；边界处饱和，避免有符号溢出）
            drawStepper([&](int dir, int steps) {
                t.data = addInt64Saturated(t.data, static_cast<long long>(dir) * steps);
            });
        }
        break;
    }
    case Tag::Float: {
        auto& t = var.get<FloatTag>();
        float v = t.data;
        ImGui::SetNextItemWidth(fitInputWidth(fmtNum(v, 3), "-9999.999", numMaxW));
        bool changed = ImGui::InputFloat("##v", &v, 0.0f, 0.0f, "%.3f");
        if (ImGui::IsItemActivated()) noteInlineActivated();
        bool const deact = ImGui::IsItemDeactivated();
        if (changed) {
            recordInlineUndo();
            t.data = v;
            markDirty();
        }
        if (deact) mPendingEditSnapshot = false;
        // 浮点：滚轮 ±0.1，Shift ±1；长按 -/+ 基础步长 0.1（连发单步按 1/2/3/5/10 倍放大）
        WheelHit const wh = hitWheel();
        showNumericTip     = wh.hovered && !wh.active;
        if (wh.dir != 0) {
            int const   steps = wh.dir * (ImGui::GetIO().KeyShift ? 10 : 1);
            float const oldV  = t.data;
            float const newV  = oldV + 0.1f * static_cast<float>(steps);
            commitWheel(wh, newV != oldV, true, [&] { t.data = newV; });
        }
        drawStepper([&](int dir, int steps) { t.data += 0.1f * static_cast<float>(dir * steps); });
        break;
    }
    case Tag::Double: {
        auto& t = var.get<DoubleTag>();
        double v = t.data;
        ImGui::SetNextItemWidth(fitInputWidth(fmtNum(v, 4), "-9999.9999", numMaxW));
        bool changed = ImGui::InputDouble("##v", &v, 0.0, 0.0, "%.4f");
        if (ImGui::IsItemActivated()) noteInlineActivated();
        bool const deact = ImGui::IsItemDeactivated();
        if (changed) {
            recordInlineUndo();
            t.data = v;
            markDirty();
        }
        if (deact) mPendingEditSnapshot = false;
        // 双精度：与 Float 相同（滚轮 ±0.1，Shift ±1；长按单步按 1/2/3/5/10 倍放大）
        WheelHit const wh = hitWheel();
        showNumericTip     = wh.hovered && !wh.active;
        if (wh.dir != 0) {
            int const    steps = wh.dir * (ImGui::GetIO().KeyShift ? 10 : 1);
            double const oldV  = t.data;
            double const newV  = oldV + 0.1 * static_cast<double>(steps);
            commitWheel(wh, newV != oldV, true, [&] { t.data = newV; });
        }
        drawStepper([&](int dir, int steps) { t.data += 0.1 * static_cast<double>(dir * steps); });
        break;
    }
    case Tag::String: {
        auto& t = var.get<StringTag>();
        std::string const key = path + "#s";
        auto& buf = bufFor(key, static_cast<std::string const&>(t), 256);
        // 字符串：随内容自动加宽（封顶 720 与可用宽度），至少保留 220*字号缩放 的起始宽度
        float const sc   = ImGui::GetFontSize() / 18.0f;
        float const maxW = std::max(160.0f, std::min(availW - 6.0f, 720.0f));
        float const minW = std::min(220.0f * sc, maxW);
        float const w    = std::clamp(fitInputWidth(std::string(buf.data()), "", maxW), minW, maxW);
        // ID 自动补全：Name（物品）、identifier（实体）、id（方块/方块实体）编辑时弹出候选列表（图标 + 中文名）
        bool              useSuggest = false;
        suggest::Kind     sgKind     = suggest::Kind::Item;
        if (name == "identifier") {
            useSuggest = true;
            sgKind     = suggest::Kind::Entity;
        } else if (name == "id") {
            useSuggest = true;
            sgKind     = suggest::Kind::Block;
        } else if (name == "Name") {
            // display/Name 是自定义显示名（任意文本），不做 ID 补全；物品 Name 才补全
            bool const isDisplayName = path == "display/Name"
                                    || (path.size() >= 12 && path.compare(path.size() - 12, 12, "/display/Name") == 0);
            useSuggest = !isDisplayName;
            sgKind     = suggest::Kind::Item;
        }
        ImGui::SetNextItemWidth(w);
        if (useSuggest) suggest::preInputKeys((path + "#sg").c_str()); // 浮层打开时先认领 ↑↓/Tab/滚轮
        bool changed = ImGui::InputText("##v", buf.data(), buf.size());
        if (ImGui::IsItemActivated()) noteInlineActivated();
        bool const done  = ImGui::IsItemDeactivatedAfterEdit();
        bool const deact = ImGui::IsItemDeactivated();
        suggest::Result sg{};
        // 注意：Enter / 鼠标点击候选时 InputText 会在同一帧失焦（done/deact=true），此时仍必须调用 draw()，
        // 由 NameSuggest 的失焦帧逻辑把候选写入 buf；否则只有 Tab / ↑↓ 生效。普通失焦时 draw() 只关闭浮层。
        if (useSuggest) {
            sg = suggest::draw((path + "#sg").c_str(), buf.data(), buf.size(), sgKind);
        }
        if (changed || sg.applied) {
            std::string val(buf.data());
            if (val != static_cast<std::string const&>(t)) {
                recordInlineUndo();
                static_cast<std::string&>(t) = val;
                markDirty();
            }
        }
        if (done || (deact && sg.applied)) eraseBuf(key);
        if (deact) mPendingEditSnapshot = false;
        break;
    }
    case Tag::ByteArray: {
        auto& arr = var.get<ByteArrayTag>();
        ImGui::TextDisabled("[%zu bytes]", arr.size());
        break;
    }
    case Tag::IntArray: {
        auto& arr = var.get<IntArrayTag>();
        ImGui::TextDisabled("[%zu ints]", arr.size());
        break;
    }
    default:
        ImGui::TextDisabled("?");
        break;
    }

    // 数值框悬停提示（长按 -/+ 的提示在按钮悬停时单独显示）
    if (showNumericTip) {
        hints::tooltip("点击数字框进入编辑后，滚轮可调值（Shift 加速）");
    }
}
} // namespace bedieditor
