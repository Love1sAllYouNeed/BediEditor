#include "ui/NbtTreeView.h"

#include "diag/Log.h"

#include <ll/api/mod/NativeMod.h>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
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

ImVec4 const kErrorColor(1.0f, 0.45f, 0.45f, 1.0f);
ImVec4 const kOkColor(0.55f, 0.90f, 0.55f, 1.0f);

ImU32 const kSelectedRowColor = IM_COL32(60, 130, 235, 80);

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
    std::string&       errOut
) {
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
    mRoot = CompoundTag{};
    mLoaded = false;
    mDirty = false;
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

CompoundTag* NbtTreeView::pasteTarget(std::string& whyNot) {
    whyNot.clear();
    if (mCtxPath.empty()) return &mRoot;

    NodeRef ref = resolvePath(mCtxPath);
    if (!ref.valid()) {
        whyNot = "上下文目标节点已不存在";
        return nullptr;
    }
    if (ref.var) {
        if (ref.var->getId() == Tag::Compound) return &ref.var->get<CompoundTag>();
        if (ref.parentCompound) return ref.parentCompound;
        whyNot = "父节点不是 Compound";
        return nullptr;
    }
    if (ref.elem) {
        Tag* t = ref.elem->get();
        if (t && t->getId() == Tag::Compound) return static_cast<CompoundTag*>(t);
        // 列表元素的父节点是 List，无法作为粘贴/导入目标
        whyNot = "目标是列表元素，其父节点是 List 而非 Compound";
        return nullptr;
    }
    whyNot = "上下文目标不是 Compound";
    return nullptr;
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
        entries.push_back(std::move(e));
    }
    if (entries.empty()) {
        warn("复制失败：选中的节点已失效");
        return;
    }
    mClipboard = std::move(entries);
    info("已复制 " + std::to_string(mClipboard.size()) + " 个节点到剪贴板");
}

void NbtTreeView::doDelete() {
    if (mSelected.empty()) {
        warn("删除失败：没有选中节点");
        return;
    }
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
    if (removed > 0) {
        mBufs.clear();
        markDirty();
    }
    if (removed == 0) {
        warn("删除失败：未找到可删除的节点");
    } else if (failed > 0) {
        warn("已删除 " + std::to_string(removed) + " 个节点，" + std::to_string(failed) + " 个节点已失效被跳过");
    } else {
        info("已删除 " + std::to_string(removed) + " 个节点");
    }
}

void NbtTreeView::doPaste() {
    if (mClipboard.empty()) {
        warn("粘贴失败：剪贴板为空（先右键复制选中的节点）");
        return;
    }
    std::string why;
    CompoundTag* target = pasteTarget(why);
    if (!target) {
        warn("粘贴失败：" + why);
        return;
    }
    size_t n = 0;
    for (auto const& e : mClipboard) {
        std::string key = e.name.empty() ? std::string("node") : e.name;
        (*target)[key] = e.value; // 同名 key 直接覆盖
        ++n;
    }
    mBufs.clear();
    pruneSelection();
    markDirty();
    info("已粘贴 " + std::to_string(n) + " 个节点（同名 key 已覆盖）");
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

    for (size_t i = 0; i < limit; ++i) {
        NodeRef const&           ref = resolvePath(paths[i]);
        CompoundTagVariant const& src = mClipboard[i].value;
        if (!ref.valid() || ref.root) {
            ++invalid;
            if (reason.empty()) reason = "节点已失效";
            continue;
        }
        if (ref.var) {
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
            (*ref.elem) = src; // 保持列表类型不变
            ++replaced;
            continue;
        }
        ++invalid;
        if (reason.empty()) reason = "节点已失效";
    }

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
    msg = "已替换 " + std::to_string(replaced) + " 个节点";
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
        (*targetComp)[name] = std::move(value);
        mBufs.clear();
        pruneSelection();
        markDirty();
        if (existed) info("已添加子标签「" + name + "」（覆盖同名旧值）");
        else info("已添加子标签「" + name + "」(" + tagTypeName(type) + ")");
        return true;
    }

    // 追加到列表
    Tag::Type const expected = targetList->mType;
    if (expected != Tag::End && expected != type) {
        mAddError = std::string("列表元素类型是 ") + tagTypeName(expected) + "，不能添加 " + tagTypeName(type);
        return false;
    }
    targetList->push_back(UniqueTagPtr(value));
    if (expected == Tag::End) targetList->mType = type;
    mBufs.clear();
    pruneSelection();
    markDirty();
    info(std::string("已向列表追加元素（") + tagTypeName(type) + "）");
    return true;
}

// ---------------------------------------------------------------------------
// 片段导出 / 导入
// ---------------------------------------------------------------------------

void NbtTreeView::openExportModal() {
    mExportError.clear();
    std::time_t t = std::time(nullptr);
    std::tm     tm{};
    localtime_s(&tm, &t);
    char stamp[32] = {};
    std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    std::snprintf(mExportName, sizeof(mExportName), "snippet_%s", stamp);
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

    // 1) 收集选中节点 -> 一个 CompoundTag（name -> value）
    CompoundTag out;
    size_t      count = 0;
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

    // 2) 生成 SNBT 并校验能解析回来
    std::string const snbt = out.toSnbt(SnbtFormat::Jsonify);
    auto const        check = CompoundTag::fromSnbt(snbt);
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
    info("已导出片段「" + name + "」（" + std::to_string(count) + " 个节点）→ snippets/" + stem + ".json");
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
    if (!parseSnippetJson(text, entry.name, name, desc, snbt, parseErr)) {
        mImportError = "导入失败：" + parseErr;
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
    for (auto& kv : tag.mTags) {
        (*target)[kv.first] = std::move(kv.second);
        ++n;
    }
    mBufs.clear();
    pruneSelection();
    markDirty();
    mImportError.clear();
    info("已导入片段「" + name + "」" + std::to_string(n) + " 个节点");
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
                    if (!parseSnippetJson(text, fallbackName, e.name, e.description, snbt, err)) {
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
        ImGui::GetWindowDrawList()->AddRectFilled(rmin, rmax, kSelectedRowColor, 2.0f);
    }
}

// ---------------------------------------------------------------------------
// 绘制
// ---------------------------------------------------------------------------

void NbtTreeView::draw() {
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
        ImGui::TextUnformatted("NBT 未加载");
        return;
    }
    bool const searching = mSearch[0] != 0;

    // 提示：NBT 可能被游戏/其它操作改动，建议每次编辑前先重新读取，避免用旧数据覆盖
    ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.35f, 1.0f), "提示：建议在每次编辑前重新读取一次（点「重新读取」获取最新数据），再修改 / 写入。");

    // ---- 工具栏 ----
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputTextWithHint("##nbtSearch", "搜索节点...", mSearch, sizeof(mSearch));
    ImGui::SameLine();
    ImGui::Checkbox("十六进制", &mHex);
    ImGui::SameLine();
    if (ImGui::Button("展开全部")) mExpandRequest = 1;
    ImGui::SameLine();
    if (ImGui::Button("折叠全部")) mExpandRequest = -1;
    if (mDirty) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "已修改（未写入）");
    }
    if (!mSelected.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("已选 %zu 项（右键菜单）", mSelected.size());
    }
    // 工具栏下方状态行：警告=红，成功=绿
    if (!mStatus.empty()) {
        ImGui::TextColored(mStatusError ? kErrorColor : kOkColor, "%s", mStatus.c_str());
    }
    ImGui::Separator();

    // ---- 树 ----
    ImGui::BeginChild("nbtTree", ImVec2(0, 0), ImGuiChildFlags_Borders);
    mTreeHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
                && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
    mRowHoveredThisFrame = false;
    if (mRightDragActive && !ImGui::IsMouseDown(ImGuiMouseButton_Right)
        && !ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        mRightDragActive = false; // 丢失了松开事件（如失焦）
    }

    if (mRoot.mTags.empty()) {
        ImGui::TextDisabled("（空 Compound）");
    } else {
        for (auto& kv : mRoot.mTags) {
            if (searching && !matches(kv.first, kv.second)) continue;
            drawNode(kv.first, kv.second, kv.first);
        }
    }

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
    ImGui::EndChild();

    // ---- 上下文菜单 ----
    if (mCtxPopupPending) {
        mCtxPopupPending = false;
        ImGui::OpenPopup("##nbtCtx");
    }
    if (ImGui::BeginPopup("##nbtCtx")) {
        if (ImGui::MenuItem("复制")) doCopy();
        if (ImGui::MenuItem("删除")) doDelete();
        if (ImGui::MenuItem("粘贴")) doPaste();
        if (ImGui::MenuItem("替换")) doReplace();
        ImGui::Separator();
        if (ImGui::MenuItem("添加子标签…")) mRequestAddChildModal = true;
        if (ImGui::MenuItem("导出为片段…")) mRequestExportModal = true;
        if (ImGui::MenuItem("导入片段…")) mRequestImportModal = true;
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
            ImGui::TextColored(kErrorColor, "%s", mAddError.c_str());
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
        ImGui::TextUnformatted("导出为片段（把选中节点写成一个 CompoundTag 并保存为 JSON）");
        ImGui::Separator();
        ImGui::SetNextItemWidth(380.0f);
        ImGui::InputText("名称", mExportName, sizeof(mExportName));
        ImGui::SetNextItemWidth(380.0f);
        ImGui::InputText("说明", mExportDesc, sizeof(mExportDesc));
        ImGui::TextDisabled("保存到 mods/BediEditor/snippets/<安全文件名>.json");
        if (!mExportError.empty()) {
            ImGui::TextColored(kErrorColor, "%s", mExportError.c_str());
        }
        if (ImGui::Button("导出")) {
            if (doExportSnippet()) {
                mExportError.clear();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("取消")) {
            mExportError.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // ---- 导入片段… 模态窗 ----
    if (ImGui::BeginPopupModal("##nbtImport", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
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
                    ImGui::TextColored(kErrorColor, "格式错误：%s", s.error.c_str());
                } else {
                    ImGui::TextDisabled("%s", utf8Truncate(s.snbt, 180).c_str());
                }
                if (ImGui::SmallButton("导入")) {
                    if (doImportSnippet(s)) closeAfter = true;
                }
                ImGui::PopID();
                ImGui::Separator();
            }
        }
        ImGui::EndChild();

        if (!mImportError.empty()) {
            ImGui::TextColored(kErrorColor, "%s", mImportError.c_str());
        }
        if (ImGui::Button("关闭")) {
            mImportError.clear();
            closeAfter = true;
        }
        if (closeAfter) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    mExpandRequest = 0;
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
        bool open = ImGui::TreeNodeEx("##node", ImGuiTreeNodeFlags_SpanAvailWidth);
        ImGui::SameLine(0.0f, 2.0f);
        drawBadge(Tag::List);
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::Text("%s  [%zu]", name.c_str(), list.size());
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

void NbtTreeView::drawLeaf(std::string const& name, CompoundTagVariant& var, std::string const& path) {
    ImGui::AlignTextToFramePadding();
    drawBadge(var.getId());
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextUnformatted(name.c_str());
    ImGui::SameLine(0.0f, 12.0f);

    switch (var.getId()) {
    case Tag::Byte: {
        auto& t = var.get<ByteTag>();
        if (mHex) {
            std::string key = path + "#h";
            char        init[32];
            std::snprintf(init, sizeof(init), "%X", static_cast<unsigned>(static_cast<unsigned char>(t.data)));
            auto& buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(80.0f);
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            bool done    = ImGui::IsItemDeactivatedAfterEdit();
            if (changed) {
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<schar>(static_cast<signed char>(v & 0xFF));
                markDirty();
            }
            if (done) eraseBuf(key);
        } else {
            // Byte 一律按数字编辑（物品 Count 等字段不能用打勾表示）
            int v = static_cast<int>(t.data);
            ImGui::SetNextItemWidth(80.0f);
            if (ImGui::InputInt("##v", &v)) {
                t.data = static_cast<schar>(std::clamp(v, -128, 127));
                markDirty();
            }
        }
        break;
    }
    case Tag::Short: {
        auto& t = var.get<ShortTag>();
        if (mHex) {
            std::string key = path + "#h";
            char        init[32];
            std::snprintf(init, sizeof(init), "%X", static_cast<unsigned>(static_cast<unsigned short>(t.data)));
            auto& buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(100.0f);
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            bool done    = ImGui::IsItemDeactivatedAfterEdit();
            if (changed) {
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<short>(static_cast<unsigned short>(v & 0xFFFF));
                markDirty();
            }
            if (done) eraseBuf(key);
        } else {
            int v = static_cast<int>(t.data);
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::InputInt("##v", &v)) {
                t.data = static_cast<short>(std::clamp(v, -32768, 32767));
                markDirty();
            }
        }
        break;
    }
    case Tag::Int: {
        auto& t = var.get<IntTag>();
        if (mHex) {
            std::string key = path + "#h";
            char        init[32];
            std::snprintf(init, sizeof(init), "%X", static_cast<unsigned>(t.data));
            auto& buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(120.0f);
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            bool done    = ImGui::IsItemDeactivatedAfterEdit();
            if (changed) {
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<int>(static_cast<unsigned>(v & 0xFFFFFFFFu));
                markDirty();
            }
            if (done) eraseBuf(key);
        } else {
            ImGui::SetNextItemWidth(120.0f);
            int v = t.data;
            if (ImGui::InputInt("##v", &v)) {
                t.data = v;
                markDirty();
            }
        }
        break;
    }
    case Tag::Int64: {
        auto& t = var.get<Int64Tag>();
        if (mHex) {
            std::string key = path + "#h";
            char        init[32];
            std::snprintf(init, sizeof(init), "%llX", static_cast<unsigned long long>(t.data));
            auto& buf = bufFor(key, init, 32);
            ImGui::SetNextItemWidth(160.0f);
            bool changed = ImGui::InputText("##v", buf.data(), buf.size(), ImGuiInputTextFlags_CharsHexadecimal);
            bool done    = ImGui::IsItemDeactivatedAfterEdit();
            if (changed) {
                unsigned long long v = std::strtoull(buf.data(), nullptr, 16);
                t.data = static_cast<int64>(v);
                markDirty();
            }
            if (done) eraseBuf(key);
        } else {
            ImGui::SetNextItemWidth(160.0f);
            int64 v = t.data;
            if (ImGui::InputScalar("##v", ImGuiDataType_S64, &v)) {
                t.data = v;
                markDirty();
            }
        }
        break;
    }
    case Tag::Float: {
        auto& t = var.get<FloatTag>();
        float v = t.data;
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::InputFloat("##v", &v, 0.1f, 1.0f, "%.3f")) {
            t.data = v;
            markDirty();
        }
        break;
    }
    case Tag::Double: {
        auto& t = var.get<DoubleTag>();
        double v = t.data;
        ImGui::SetNextItemWidth(140.0f);
        if (ImGui::InputDouble("##v", &v, 0.1, 1.0, "%.4f")) {
            t.data = v;
            markDirty();
        }
        break;
    }
    case Tag::String: {
        auto& t = var.get<StringTag>();
        std::string const key = path + "#s";
        auto& buf = bufFor(key, static_cast<std::string const&>(t), 256);
        ImGui::SetNextItemWidth(280.0f);
        bool changed = ImGui::InputText("##v", buf.data(), buf.size());
        bool done    = ImGui::IsItemDeactivatedAfterEdit();
        if (changed) {
            std::string val(buf.data());
            if (val != static_cast<std::string const&>(t)) {
                static_cast<std::string&>(t) = val;
                markDirty();
            }
        }
        if (done) eraseBuf(key);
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
}

} // namespace bedieditor
