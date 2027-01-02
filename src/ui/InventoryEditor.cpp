#include "ui/InventoryEditor.h"

#include "diag/Log.h"
#include "ui/GameAssets.h"
#include "ui/NameSuggest.h"
#include "ui/NbtTreeView.h"
#include "ui/UiHints.h"
#include "ui/UiLayout.h"
#include "ui/UiTheme.h"

#include <mc/deps/nbt/CompoundTag.h>
#include <mc/deps/nbt/ListTag.h>
#include <mc/deps/nbt/UniqueTagPtr.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <chrono> // OpenPopupStack / BeginPopupStack（嵌套弹窗判定，用于 Esc 不误关编辑器）

#include <algorithm>
#include <cmath>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bedieditor::inv {

// 外部 close() 可能来自游戏输入线程（InputHandler 快捷键 / 关闭淡出），不能直接改 g（渲染线程可能正在 draw 中使用 g.list）。
// 这里只置原子请求位，由渲染线程在 inv::draw 开头安全地完成关闭。
std::atomic<bool> sCloseRequest{false};

namespace {

// 弹窗标题 + 稳定 ID：ImGui 的 "###" 之后部分决定 ID，变化的前半段只影响可见标题。
// 这样标题能按 Inventory / EnderChest 显示中文，同时弹窗 ID 恒为 "inventoryEditor"（对应 lead 文档里的
// "##inventoryEditor" 语义；OpenPopup 与 BeginPopupModal 使用同一个完整字符串）。
constexpr char const* kPopupSuffix = "###inventoryEditor";
constexpr char const* kUndoApply   = "物品栏编辑";
constexpr char const* kUndoAdd    = "物品栏编辑：添加物品";
constexpr char const* kUndoDelete = "物品栏编辑：删除物品";

// 物品栏顶层的 Damage 字段是元数据（数据值），不是耐久损坏值；损坏值在 tag/Damage。
constexpr char const* kMetaTip =
    "元数据（Damage）：物品的数据值（0–65535），用于区分变种（如羊毛颜色、药水类型、木头种类等），不是耐久损坏值。\n"
    "物品的损坏值在 tag 内的 Damage（Int，0 = 全新）字段；可在下方 tag 树编辑，或按住 Ctrl 双击提示中的「Damage」快速添加。";

// ---------------------------------------------------------------------------
// 字符串辅助
// ---------------------------------------------------------------------------

std::string trimCopy(std::string_view s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && static_cast<unsigned char>(s[a]) <= ' ') ++a;
    while (b > a && static_cast<unsigned char>(s[b - 1]) <= ' ') --b;
    return std::string(s.substr(a, b - a));
}

std::string lowerCopy(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// 按 UTF-8 字符边界截断到 maxW 像素内，末尾加省略号。
std::string elideToWidth(std::string const& s, float maxW) {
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

// 规范化后的物品 ID 校验：非空、<=255 字节（idBuf 可容纳）、无空白/控制字符、含 "命名空间:ID"。
// 允许任意未在内置表中的自定义 ID（模组 / 附加包），只拦截明显会写坏 NBT 的非法值。
bool validateItemId(std::string const& id, std::string& why) {
    if (id.empty()) {
        why = "物品 ID 不能为空（请填写 ID 或按 Tab 选择候选）";
        return false;
    }
    if (id.size() > 255) {
        why = "物品 ID 过长（最多 255 字节）";
        return false;
    }
    for (unsigned char const c : id) {
        if (c <= ' ' || c == 0x7F) {
            why = "物品 ID 不能包含空白或控制字符";
            return false;
        }
    }
    auto const colon = id.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= id.size()) {
        why = "物品 ID 格式无效（应形如 minecraft:apple 或 命名空间:ID）";
        return false;
    }
    return true;
}

std::string zhForItem(std::string const& name) {
    if (name.empty()) return {};
    std::string const norm = assets::normalizeId(name);
    auto              good = [&name, &norm](std::string const& z) {
        return !z.empty() && z != name && z != norm;
    };
    std::string zh = assets::itemZh(name);
    if (good(zh)) return zh;
    // 物品栏中的方块物品（如 stone / oak_planks）不在 item.* 本地化表中：回退方块中文名。
    zh = assets::blockZh(name);
    if (good(zh)) return zh;
    return {};
}

// ---------------------------------------------------------------------------
// NBT 字段读取 / 写入（不抛出异常：按 Tag::Type 分派）
// ---------------------------------------------------------------------------

CompoundTag* listCompoundAt(ListTag* list, int index) {
    if (!list || index < 0 || static_cast<size_t>(index) >= list->size()) return nullptr;
    Tag* t = (*list)[static_cast<size_t>(index)].get();
    if (!t || t->getId() != Tag::Compound) return nullptr;
    return static_cast<CompoundTag*>(t);
}

// 读取整数字段。Byte 按无符号 8 位、Short 按无符号 16 位解释（Count 1..255、Damage 0..65535）。
bool readNumeric(CompoundTag const& c, std::string_view key, long long& out) {
    auto it = c.mTags.find(key);
    if (it == c.mTags.end()) return false;
    switch (it->second.getId()) {
    case Tag::Byte:  out = static_cast<long long>(static_cast<unsigned char>(it->second.get<ByteTag>().data)); return true;
    case Tag::Short: out = static_cast<long long>(static_cast<unsigned short>(it->second.get<ShortTag>().data)); return true;
    case Tag::Int:   out = static_cast<long long>(it->second.get<IntTag>().data); return true;
    case Tag::Int64: out = static_cast<long long>(it->second.get<Int64Tag>().data); return true;
    default:         return false;
    }
}

bool readName(CompoundTag const& c, std::string& out) {
    auto it = c.mTags.find("Name");
    if (it == c.mTags.end() || it->second.getId() != Tag::String) return false;
    out = it->second.get<StringTag>();
    return true;
}

void writeStringField(CompoundTag& c, std::string_view key, std::string const& value) {
    auto it = c.mTags.find(key);
    if (it != c.mTags.end() && it->second.getId() == Tag::String) {
        it->second.get<StringTag>() = value;
    } else {
        c[key] = StringTag{value};
    }
}

// 写整数字段：尽量保留已有整数类型（受 allow* 限制），否则用 preferred。
void writeIntFieldPreserve(
    CompoundTag&      c,
    std::string_view  key,
    long long         value,
    Tag::Type         preferred,
    bool              allowByte,
    bool              allowShort,
    bool              allowInt,
    bool              allowInt64
) {
    Tag::Type type = preferred;
    auto      it   = c.mTags.find(key);
    if (it != c.mTags.end()) {
        Tag::Type const cur = it->second.getId();
        if ((cur == Tag::Byte && allowByte) || (cur == Tag::Short && allowShort) || (cur == Tag::Int && allowInt)
            || (cur == Tag::Int64 && allowInt64)) {
            type = cur;
        }
    }
    switch (type) {
    case Tag::Byte:
        c[key] = ByteTag{static_cast<schar>(static_cast<unsigned char>(value & 0xFF))};
        break;
    case Tag::Short:
        c[key] = ShortTag{static_cast<short>(static_cast<unsigned short>(value & 0xFFFF))};
        break;
    case Tag::Int:
        c[key] = IntTag{static_cast<int>(value)};
        break;
    case Tag::Int64:
    default:
        c[key] = Int64Tag{static_cast<int64>(value)};
        break;
    }
}

// ---------------------------------------------------------------------------
// 槽位映射（槽位 → 列表首项；重复 / 越界 / 非 Compound 条目统计）
// ---------------------------------------------------------------------------

struct SlotView {
    int         listIndex = -1; // -1 = 空槽位（无物品，或仅有缺 Name/air 的占位条目）
    int         placeholderIndex = -1; // 缺 Name / air 占位条目（视为空槽位；添加物品时移除）
    std::string name;
    int         count     = 1;
    int         damage    = 0;
    int         dupCount  = 0;  // 映射到该槽位的条目总数（首项 + 重复项；有首项时 >= 1）
    bool        hasName   = false;
    bool        hasTag    = false;
};

struct SlotMap {
    int                   slotCount = 36;
    std::vector<SlotView> slots;
    int                   duplicateEntries = 0; // 重复槽位（非首项）条目数
    int                   overflow         = 0; // Slot 越界 / 缺失且列表下标越界
    int                   invalid          = 0; // 非 Compound / 空指针条目
    int                   missingSlotUsed  = 0; // 缺少 Slot、按列表下标归位的条目数
};

SlotMap buildSlotMap(ListTag const& list, int slotCount) {
    SlotMap m;
    m.slotCount = std::max(1, slotCount);
    m.slots.resize(static_cast<size_t>(m.slotCount));

    for (size_t i = 0; i < list.size(); ++i) {
        Tag* t = list[i].get();
        if (!t || t->getId() != Tag::Compound) {
            ++m.invalid;
            continue;
        }
        auto& c = *static_cast<CompoundTag*>(t);

        long long slotVal = 0;
        bool const hasSlot = readNumeric(c, "Slot", slotVal);
        int        slot    = -1;
        if (hasSlot) {
            if (slotVal >= 0 && slotVal < m.slotCount) {
                slot = static_cast<int>(slotVal);
            } else {
                ++m.overflow;
                continue;
            }
        } else {
            // 缺失 Slot：按列表下标归位
            if (i < static_cast<size_t>(m.slotCount)) {
                slot = static_cast<int>(i);
                ++m.missingSlotUsed;
            } else {
                ++m.overflow;
                continue;
            }
        }

        // 空槽位占位条目：Bedrock 玩家 Inventory 里常见「只有 Slot/Count、没有 Name」或 Name 为 air 的条目。
        // 这类条目按空槽位处理：不显示图标/问号、不计入「已用格数」；添加物品时移除该占位条目。
        std::string probeName;
        bool const  probeHasName = readName(c, probeName);
        std::string const trimmedName = trimCopy(probeName);
        bool const  emptyEntry = !probeHasName || trimmedName.empty() || lowerCopy(trimmedName) == "minecraft:air";
        SlotView& v = m.slots[static_cast<size_t>(slot)];
        if (emptyEntry) {
            if (v.placeholderIndex < 0) v.placeholderIndex = static_cast<int>(i);
            continue;
        }
        if (v.listIndex >= 0) {
            // 重复槽位：只显示第一个
            ++v.dupCount;
            ++m.duplicateEntries;
            continue;
        }
        v.listIndex = static_cast<int>(i);
        v.dupCount  = 1;
        v.hasName   = true;
        v.name      = trimmedName;
        long long cv = 0;
        v.count = readNumeric(c, "Count", cv) ? static_cast<int>(std::clamp<long long>(cv, 1, 255)) : 1;
        long long dv = 0;
        v.damage = readNumeric(c, "Damage", dv) ? static_cast<int>(std::clamp<long long>(dv, 0, 65535)) : 0;
        auto tagIt = c.mTags.find("tag");
        if (tagIt != c.mTags.end() && tagIt->second.getId() != Tag::End) {
            v.hasTag = true;
        }
    }
    return m;
}

// ---------------------------------------------------------------------------
// 编辑器状态
// ---------------------------------------------------------------------------

struct EditorState {
    // 生命周期
    bool        open           = false; // 逻辑上打开（open() 之后、close() / 用户关闭之前）
    bool        popupOpen      = false; // BeginPopupModal 当前确实打开着
    bool        needOpenPopup  = false;
    bool        closeRequested = false; // 外部 close() 请求：不应用未提交修改，直接关
    // 弹窗依附于打开它的 NbtTreeView 窗口 ID 栈（主窗口 / 独立窗口页签都会调用 draw()）。
    // 只在 owner 栈里绘制 / 关闭；同一帧其它实例的调用直接忽略。
    ImGuiID     ownerPopupId  = 0;
    int         lastOwnerFrame = 0;
    std::string path;
    Kind        kind      = Kind::Inventory;
    int         slotCount = 36;
    ListTag*    list      = nullptr; // 由 lead 的 mRoot 持有；打开期间保持有效

    // 选中与工作副本
    int         selectedSlot = -1;
    int         workingIndex = -1; // 选中槽位首项在 list 中的下标；-1 = 空槽位
    char        idBuf[256]   = {};
    int         count        = 1;
    int         damage       = 0;
    std::string baseId;            // 当前物品原始 Name（用于判断“未应用修改”）
    int         baseCount  = 1;
    int         baseDamage = 0;

    // tag 编辑
    NbtTreeView tagTree;
    std::string tagBaseSnbt;            // 载入 / 应用后的 tag 基准 SNBT（判断是否真的有 tag 修改）
    bool        tagNonCompound = false; // 原有 tag 不是 Compound（以空 tag 载入；编辑后应用才替换）

    // 添加物品（空槽位）
    char addIdBuf[256] = {};

    // 提示 / 状态
    std::string status;
    bool        statusError = false;
    float       hintHover[4] = {0.0f, 0.0f, 0.0f, 0.0f}; // display / ench / Unbreakable / Damage 提示词的悬停加粗动画
    float       tagHeight = 260.0f; // tag 编辑区高度（120..600，可在弹窗内拖拽分隔条调整；保存到 ui.json invTagHeight）

    // Esc 判定：上一帧是否存在嵌套弹窗（NbtTreeView 的右键菜单 / 小模态窗）
    bool nestedPopupPrev = false;

    // 打开淡入 / 关闭淡出（随 UiTheme::animPage() 总开关）
    bool                               animStarted = false;
    bool                               fadingOut   = false;
    std::chrono::steady_clock::time_point animStart;
    std::chrono::steady_clock::time_point fadeStart;
};

EditorState g;

void setStatus(bool error, std::string const& msg) {
    g.status      = msg;
    g.statusError = error;
}

void emitUndo(std::function<void(char const*)> const& pushUndo, char const* label) {
    if (pushUndo) pushUndo(label);
}

void emitDirty(std::function<void()> const& markDirty) {
    if (markDirty) markDirty();
}

// tag 是否真的被改过：NbtTreeView::dirty() 是粘性标记（改了又改回基线也可能仍为 true），
// 这里再与载入/应用后的基准 SNBT 比较，避免“无实际变化却写回 / 删除空 tag”。
bool tagDirtyNow() {
    if (!g.tagTree.loaded() || !g.tagTree.dirty()) return false;
    return g.tagTree.toSnbt() != g.tagBaseSnbt;
}

bool workingDirtyNow() {
    if (g.workingIndex < 0 || !g.list) return false;
    if (trimCopy(g.idBuf) != g.baseId) return true;
    if (g.count != g.baseCount) return true;
    if (g.damage != g.baseDamage) return true;
    return tagDirtyNow();
}

void resetSession() {
    g.selectedSlot   = -1;
    g.workingIndex   = -1;
    g.idBuf[0]       = 0;
    g.count          = 1;
    g.damage         = 0;
    g.baseId.clear();
    g.baseCount      = 1;
    g.baseDamage     = 0;
    g.tagTree.clear();
    g.tagBaseSnbt.clear();
    g.tagNonCompound = false;
    g.status.clear();
    g.statusError    = false;
    g.addIdBuf[0]     = 0;
    g.nestedPopupPrev = false;
    for (float& h : g.hintHover) h = 0.0f;
    g.tagHeight = std::clamp(UiTheme::getInstance().settings().invTagHeight, UiTheme::kMinInvTagHeight, UiTheme::kMaxInvTagHeight);
}

void resetAll() {
    g.tagTree.setEmbedded(true); // 内嵌 tag 树：不触发全局物品栏关闭/绘制/入口按钮
    resetSession();
    g.open           = false;
    g.popupOpen      = false;
    g.needOpenPopup  = false;
    g.closeRequested = false;
    g.ownerPopupId   = 0;
    g.lastOwnerFrame = 0;
    g.path.clear();
    g.kind      = Kind::Inventory;
    g.slotCount = 36;
    g.list      = nullptr;
    g.animStarted = false;
    g.fadingOut   = false;
}

// 多个 NbtTreeView 实例（主窗口 + 独立窗口页签）都会调用 draw()。若 owner 窗口已连续一整帧没有被绘制
// （例如页签被隐藏 / 窗口被关闭），弹窗若留在 OpenPopupStack 里会变成“隐藏的模态窗”挡住输入；
// 这里从非 owner 的调用中把它清掉。调用方随后 resetAll()。
void closeStalePopup() {
    if (g.ownerPopupId != 0) {
        ImGuiContext& c = *GImGui;
        for (int i = c.OpenPopupStack.Size - 1; i >= 0; --i) {
            if (c.OpenPopupStack[i].PopupId == g.ownerPopupId) {
                ImGui::ClosePopupToLevel(i, true);
                break;
            }
        }
        diag::log("InventoryEditor: closed stale popup (owner tree not drawn)");
    }
    resetAll();
}

// 载入选中槽位的数据到工作副本（不修改列表）。map 可传入已构建的映射以避免重复扫描。
void loadWorkingFromSlot(int slot, SlotMap const* mapPtr = nullptr) {
    SlotMap local;
    if (!mapPtr) {
        local = g.list ? buildSlotMap(*g.list, g.slotCount) : SlotMap{};
        local.slotCount = g.slotCount;
        local.slots.resize(static_cast<size_t>(g.slotCount));
        mapPtr = &local;
    }

    g.selectedSlot   = (slot >= 0 && slot < g.slotCount) ? slot : 0;
    g.workingIndex   = -1;
    g.idBuf[0]       = 0;
    g.count          = 1;
    g.damage         = 0;
    g.baseId.clear();
    g.baseCount      = 1;
    g.baseDamage     = 0;
    g.addIdBuf[0]    = 0;
    g.tagNonCompound = false;
    g.tagTree.clear();

    std::string tagSnbt = "{}";
    SlotView const* v   = (g.selectedSlot >= 0 && g.selectedSlot < static_cast<int>(mapPtr->slots.size()))
                            ? &mapPtr->slots[static_cast<size_t>(g.selectedSlot)]
                            : nullptr;
    if (g.list && v && v->listIndex >= 0) {
        g.workingIndex = v->listIndex;
        g.baseId       = v->name;
        g.baseCount    = v->count;
        g.baseDamage   = v->damage;
        g.count        = v->count;
        g.damage       = v->damage;
        std::snprintf(g.idBuf, sizeof(g.idBuf), "%s", v->name.c_str());

        if (CompoundTag const* comp = listCompoundAt(g.list, v->listIndex)) {
            auto it = comp->mTags.find("tag");
            if (it != comp->mTags.end()) {
                if (it->second.getId() == Tag::Compound) {
                    tagSnbt = it->second.get<CompoundTag>().toSnbt(SnbtFormat::Jsonify);
                } else if (it->second.getId() != Tag::End) {
                    g.tagNonCompound = true;
                }
            }
        }
    }

    if (!g.tagTree.loadFromSnbt(tagSnbt)) {
        g.tagTree.loadFromSnbt("{}");
        if (g.workingIndex >= 0) g.tagNonCompound = true;
    }
    if (g.tagTree.loaded()) g.tagTree.clearDirty(); // 载入即基线
    g.tagBaseSnbt = g.tagTree.loaded() ? g.tagTree.toSnbt() : std::string("{}");
}

// 列表被外部改动 / 条目下标变化时：丢弃未应用的编辑并重新载入当前槽位，避免写错条目。
void syncSelection(SlotMap const& map) {
    if (!g.list) return;
    if (g.selectedSlot < 0 || g.selectedSlot >= g.slotCount) g.selectedSlot = 0;
    int const expected = (g.selectedSlot >= 0 && g.selectedSlot < static_cast<int>(map.slots.size()))
                           ? map.slots[static_cast<size_t>(g.selectedSlot)].listIndex
                           : -1;
    if (expected != g.workingIndex) {
        bool const hadEdits = g.workingIndex >= 0 && workingDirtyNow();
        loadWorkingFromSlot(g.selectedSlot, &map);
        if (hadEdits) setStatus(true, "列表数据已变化，未应用的修改已丢弃");
    }
}

// 把工作副本写回选中的物品 Compound（保留其它键与已有数值类型）。
bool applyWorking(std::function<void(char const*)> const& pushUndo, std::function<void()> const& markDirty) {
    if (!g.list || g.workingIndex < 0) {
        setStatus(true, "没有选中的物品");
        return false;
    }
    if (static_cast<size_t>(g.workingIndex) >= g.list->size()) {
        setStatus(true, "物品条目已不存在，请重新选择槽位");
        return false;
    }
    CompoundTag* comp = listCompoundAt(g.list, g.workingIndex);
    if (!comp) {
        setStatus(true, "所选条目不是 Compound 标签，无法编辑");
        return false;
    }

    std::string const id = assets::normalizeId(trimCopy(g.idBuf));
    {
        std::string why;
        if (!validateItemId(id, why)) {
            setStatus(true, why);
            diag::log("InventoryEditor: apply rejected, invalid item ID");
            return false;
        }
    }
    int const  newCount  = std::clamp(g.count, 1, 255);
    int const  newDamage = std::clamp(g.damage, 0, 65535);
    bool const clamped   = (newCount != g.count) || (newDamage != g.damage);

    // 先校验 tag，再快照 / 修改（避免解析失败却已入撤销栈）
    bool const  tagDirty = tagDirtyNow();
    CompoundTag newTag;
    bool        writeTag = false;
    bool        eraseTag = false;
    if (tagDirty) {
        auto parsed = CompoundTag::fromSnbt(g.tagTree.toSnbt());
        if (!parsed) {
            setStatus(true, "tag 不是合法的 SNBT，无法应用");
            diag::log("InventoryEditor: apply rejected, tag SNBT parse failed");
            return false;
        }
        newTag = std::move(*parsed);
        if (newTag.empty()) eraseTag = true;
        else writeTag = true;
    }

    long long slotVal    = 0;
    bool const hasSlotNum = readNumeric(*comp, "Slot", slotVal);
    bool const needSlot   = !hasSlotNum || slotVal < 0 || slotVal >= g.slotCount;

    // ---- 快照后修改 ----
    emitUndo(pushUndo, kUndoApply);

    if (needSlot) writeIntFieldPreserve(*comp, "Slot", g.selectedSlot, Tag::Byte, true, true, true, true);
    writeStringField(*comp, "Name", id);
    writeIntFieldPreserve(*comp, "Count", newCount, Tag::Byte, true, true, true, true);
    // Damage：保留 Short/Int/Int64；原为 Byte 时升级为 Short（避免 0..65535 截断）
    writeIntFieldPreserve(*comp, "Damage", newDamage, Tag::Short, false, true, true, true);
    if (eraseTag) {
        comp->erase("tag");
        g.tagNonCompound = false;
    } else if (writeTag) {
        (*comp)["tag"] = CompoundTagVariant(std::move(newTag));
        g.tagNonCompound = false;
    }

    emitDirty(markDirty);

    // 同步基线 / 工作副本
    g.baseId     = id;
    g.baseCount  = newCount;
    g.baseDamage = newDamage;
    std::snprintf(g.idBuf, sizeof(g.idBuf), "%s", id.c_str());
    g.count  = newCount;
    g.damage = newDamage;
    if (tagDirty) {
        g.tagBaseSnbt = g.tagTree.toSnbt();
        g.tagTree.clearDirty();
    }
    setStatus(false, clamped ? "已应用（数量 / 元数据已按范围修正）" : "已应用");
    diag::log("InventoryEditor: applied item slot=%d id=%s count=%d damage=%d tag=%s", g.selectedSlot, id.c_str(), newCount, newDamage, writeTag ? "written" : (eraseTag ? "removed" : "kept"));
    return true;
}

bool addItemToSelectedSlot(std::function<void(char const*)> const& pushUndo, std::function<void()> const& markDirty) {
    if (!g.list) {
        setStatus(true, "列表无效");
        return false;
    }
    if (g.selectedSlot < 0 || g.selectedSlot >= g.slotCount) {
        setStatus(true, "请先选择一个空槽位");
        return false;
    }
    if (g.list->mType != Tag::End && g.list->mType != Tag::Compound) {
        setStatus(true, "当前列表不是 Compound 列表，无法添加物品");
        return false;
    }
    SlotMap const map = buildSlotMap(*g.list, g.slotCount);
    int         placeholder = -1;
    if (g.selectedSlot < static_cast<int>(map.slots.size())) {
        SlotView const& sv = map.slots[static_cast<size_t>(g.selectedSlot)];
        if (sv.listIndex >= 0) {
            setStatus(true, "该槽位已有物品（如需替换请先删除原物品）");
            return false;
        }
        placeholder = sv.placeholderIndex;
    }
    std::string const id = assets::normalizeId(trimCopy(g.addIdBuf));
    {
        std::string why;
        if (!validateItemId(id, why)) {
            setStatus(true, why);
            return false;
        }
    }

    emitUndo(pushUndo, kUndoAdd);
    if (placeholder >= 0 && placeholder < static_cast<int>(g.list->size())) {
        g.list->erase(g.list->begin() + placeholder); // 先移除空槽位占位条目，避免同槽位残留无 Name 条目
    }
    CompoundTag item;
    item.putByte("Slot", static_cast<uchar>(g.selectedSlot));
    item.putString("Name", id);
    item.putByte("Count", static_cast<uchar>(1));
    item.putShort("Damage", static_cast<short>(0));
    g.list->add(std::make_unique<CompoundTag>(std::move(item)));
    g.list->mType = Tag::Compound;
    emitDirty(markDirty);

    loadWorkingFromSlot(g.selectedSlot);
    setStatus(false, "已添加物品：" + id);
    diag::log("InventoryEditor: added item slot=%d id=%s", g.selectedSlot, id.c_str());
    return true;
}

bool deleteSelectedItem(std::function<void(char const*)> const& pushUndo, std::function<void()> const& markDirty) {
    if (!g.list || g.workingIndex < 0 || static_cast<size_t>(g.workingIndex) >= g.list->size()) {
        setStatus(true, "当前槽位没有可删除的物品");
        return false;
    }
    if (!listCompoundAt(g.list, g.workingIndex)) {
        setStatus(true, "所选条目不是 Compound 标签，无法删除");
        return false;
    }
    int const index = g.workingIndex;

    emitUndo(pushUndo, kUndoDelete);
    g.list->erase(g.list->begin() + index);
    emitDirty(markDirty);

    // 同槽位可能还有重复条目：重新映射（首项可能是原来的第二个），否则为空槽位。
    SlotMap map = buildSlotMap(*g.list, g.slotCount);
    bool const stillThere = g.selectedSlot >= 0 && g.selectedSlot < static_cast<int>(map.slots.size())
                         && map.slots[static_cast<size_t>(g.selectedSlot)].listIndex >= 0;
    int const keepSlot = g.selectedSlot;
    loadWorkingFromSlot(keepSlot, &map);
    setStatus(false, stillThere ? "已删除物品（该槽位仍有重复条目，已显示下一个）" : "已删除物品");
    diag::log("InventoryEditor: deleted item slot=%d index=%d", keepSlot, index);
    return true;
}

void resetWorking() {
    if (!g.list) return;
    int const slot = g.selectedSlot;
    loadWorkingFromSlot(slot);
    setStatus(false, g.workingIndex >= 0 ? "已重置为物品当前数据" : "已重置");
}

// 切换选中槽位：若有未应用的修改，先自动应用（失败则取消切换并保留原选中）。
bool selectSlot(int slot, std::function<void(char const*)> const& pushUndo, std::function<void()> const& markDirty) {
    if (!g.list || slot < 0 || slot >= g.slotCount) return false;
    if (slot == g.selectedSlot) return true;
    bool applied = false;
    if (g.workingIndex >= 0 && workingDirtyNow()) {
        if (!applyWorking(pushUndo, markDirty)) return false; // 保持原选中并显示错误
        applied = true;
    }
    SlotMap map = buildSlotMap(*g.list, g.slotCount);
    loadWorkingFromSlot(slot, &map);
    // 自动应用成功时保留 "已应用" 提示；普通切换则清掉上一个槽位留下的提示（避免误显示）。
    if (!applied) {
        g.status.clear();
        g.statusError = false;
    }
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// 公开 API：open / isOpen / close
// ---------------------------------------------------------------------------

void open(std::string const& path, Kind kind, ListTag* list) {
    if (!list) {
        diag::log("InventoryEditor: open called with null list (path=%s)", path.c_str());
        close();
        return;
    }
    sCloseRequest.store(false, std::memory_order_release); // 新的打开请求覆盖尚未处理的关闭请求
    bool reusePopup = g.popupOpen;
    if (reusePopup && !ImGui::IsPopupOpen("###inventoryEditor", ImGuiPopupFlags_None)) {
        // 弹窗已被外部（切页 / 关闭时 closeOpenPopups）关掉：不要复用，下一帧重新 OpenPopup
        g.popupOpen      = false;
        g.closeRequested = false;
        reusePopup       = false;
    }
    g.tagTree.setEmbedded(true);

    resetSession();
    g.open           = true;
    g.closeRequested = false;
    g.animStarted    = false;
    g.fadingOut      = false;
    g.path           = path;
    g.kind           = kind;
    g.list           = list;
    g.slotCount      = (kind == Kind::Inventory) ? 36 : 27;
    g.needOpenPopup  = !reusePopup;

    SlotMap map = buildSlotMap(*list, g.slotCount);
    int     initial = 0;
    for (int s = 0; s < g.slotCount; ++s) {
        if (map.slots[static_cast<size_t>(s)].listIndex >= 0) {
            initial = s;
            break;
        }
    }
    loadWorkingFromSlot(initial, &map);
    diag::log(
        "InventoryEditor: open path=%s kind=%s listSize=%d slots=%d initialSlot=%d",
        path.c_str(),
        kind == Kind::Inventory ? "Inventory" : "EnderChest",
        static_cast<int>(list->size()),
        g.slotCount,
        initial
    );
}

bool isOpen() {
    return g.open;
}

void close() {
    // 线程安全：只置请求位；真正关闭在渲染线程 inv::draw 开头完成（见 applyCloseRequest）。
    sCloseRequest.store(true, std::memory_order_release);
}

// ---------------------------------------------------------------------------
// 绘制
// ---------------------------------------------------------------------------

void draw(std::function<void(char const*)> pushUndo, std::function<void()> markDirty) {
    // 处理外部关闭请求（渲染线程）：丢弃未应用修改，不触发 pushUndo / markDirty；随后由既有流程关闭弹窗。
    if (sCloseRequest.exchange(false, std::memory_order_acq_rel)) {
        if (!g.open && !g.popupOpen) {
            g.list = nullptr;
        } else {
            g.open           = false;
            g.closeRequested = true;
            g.list           = nullptr;
            g.needOpenPopup  = false;
            g.workingIndex   = -1;
            g.tagTree.clear();
            g.status.clear();
            g.statusError = false;
            diag::log("InventoryEditor: close (external)");
        }
    }
    if (!g.open && !g.popupOpen) {
        resetAll();
        return;
    }

    // 弹窗标题（按类型变化；"###inventoryEditor" 保证弹窗 ID 稳定）
    char popupName[256];
    std::snprintf(
        popupName,
        sizeof(popupName),
        "%s%s",
        (g.kind == Kind::Inventory) ? "物品栏编辑 — 玩家物品栏（Inventory）" : "物品栏编辑 — 末影箱（EnderChestInventory）",
        kPopupSuffix
    );

    ImGuiContext& gctx      = *GImGui;
    int const     frame     = gctx.FrameCount;
    ImGuiID const herePopupId = ImGui::GetID(popupName); // 当前调用窗口 ID 栈下的弹窗 ID

    // 同一帧可能有多个 NbtTreeView 实例（主窗口 + 独立窗口页签）各自调用 draw()；弹窗 ID 依赖调用窗口的
    // ID 栈，因此只在“打开它的那个 ID 栈”（owner）里绘制 / 关闭；其它实例的调用直接忽略（不 reset、不误关）。
    if (g.ownerPopupId != 0 && herePopupId != g.ownerPopupId) {
        // owner 上一帧也没绘制 → 弹窗已无处提交，清理残留模态窗（避免隐藏模态挡住输入）。
        if (g.lastOwnerFrame != 0 && frame > g.lastOwnerFrame + 1) closeStalePopup();
        return;
    }
    if (g.ownerPopupId == 0) g.ownerPopupId = herePopupId;
    if (g.lastOwnerFrame == frame && g.popupOpen) return; // 同一帧、同一 ID 栈重复调用
    g.lastOwnerFrame = frame;

    // ---- 打开 / 关闭生命周期 ----
    if (!g.popupOpen) {
        if (g.open && g.list && g.needOpenPopup) {
            ImGui::OpenPopup(popupName);
            g.needOpenPopup = false;
        } else if (!g.open || !g.list) {
            resetAll();
            return;
        }
    }

    ImGuiViewport const* vp   = ImGui::GetMainViewport();
    float const          maxW = std::max(560.0f, vp->WorkSize.x - 24.0f);
    float const          maxH = std::max(440.0f, vp->WorkSize.y - 24.0f);
    float const          minW = std::min(700.0f, maxW);
    float const          minH = std::min(520.0f, maxH);
    // 弹窗默认尺寸随字号缩放（大字号下字段/按钮/tag 区不被裁切）
    float const          fsScale = std::clamp(ImGui::GetFontSize() / 20.0f, 1.0f, 1.25f);
    float const          wantW   = std::min(900.0f * fsScale, maxW);
    float const          wantH   = std::min(820.0f * fsScale, maxH);

    ImGui::SetNextWindowSizeConstraints(ImVec2(minW, minH), ImVec2(maxW, maxH));
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(wantW, wantH), ImGuiCond_Appearing);

    // ---- 打开淡入 / 关闭淡出 ----
    // 与主窗口一致：动画开启时约 0.18s 淡入、0.16s 淡出（smoothstep / easeOutCubic），并同步淡入遮罩。
    UiTheme&   th  = UiTheme::getInstance();
    bool const anim = th.animPage();
    auto const now = std::chrono::steady_clock::now();
    float alpha = 1.0f;
    if (g.fadingOut) {
        float const t = std::clamp(std::chrono::duration<float>(now - g.fadeStart).count() / 0.16f, 0.0f, 1.0f);
        alpha         = 1.0f - t * t * (3.0f - 2.0f * t);
    } else if (anim) {
        if (g.animStarted) {
            float const t = std::clamp(std::chrono::duration<float>(now - g.animStart).count() / 0.18f, 0.0f, 1.0f);
            alpha         = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); // easeOutCubic
        } else {
            alpha = 0.0f;
        }
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    {
        ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_ModalWindowDimBg);
        dim.w *= alpha;
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, dim);
    }

    ImGuiWindowFlags const modalFlags =
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    // 不使用 p_open（标题栏 X）：关闭统一走底部「关闭」按钮 / Esc，以便先自动应用未提交修改。
    bool const modal = ImGui::BeginPopupModal(popupName, nullptr, modalFlags);
    if (!modal) {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        if (g.popupOpen) {
            // 弹窗被外部原因关闭（例如宿主窗口销毁）：清理状态，避免遗留悬空 list 指针。
            resetAll();
        } else if (g.open && g.list) {
            g.needOpenPopup = true; // 打开失败：下一帧重试
        }
        return;
    }
    g.popupOpen = true;
    if (!g.animStarted) {
        g.animStarted = true;
        g.animStart   = now;
    }

    // 外部 close() 请求（或列表失效）：不应用未提交修改，直接关闭。
    if (g.closeRequested || !g.open || !g.list) {
        ImGui::CloseCurrentPopup();
        g.popupOpen = false;
        ImGui::EndPopup();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        resetAll();
        return;
    }
    // 关闭淡出期间屏蔽交互（用 ItemFlag 而不是 BeginDisabled，避免样式再乘 DisabledAlpha 导致画面突然变暗）
    if (g.fadingOut) ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);

    // 本弹窗在 OpenPopupStack 中的下标：之后若 Size 更大，说明有嵌套弹窗（NbtTreeView 的菜单/小模态窗）。
    int const myPopupIndex = gctx.BeginPopupStack.Size - 1;
    bool const textWasActive  = ImGui::GetIO().WantTextInput; // 上一帧是否有输入框激活（Esc 先交给输入框 / 补全浮层）
    bool const nestedPopupPrev = g.nestedPopupPrev;

    float const availW  = ImGui::GetContentRegionAvail().x;
    float const availH  = ImGui::GetContentRegionAvail().y;
    float const spacing = ImGui::GetStyle().ItemSpacing.y;
    float const frameH  = ImGui::GetFrameHeight();
    float const footerH = frameH + 10.0f;
    float const bodyH   = std::max(120.0f, availH - footerH - spacing * 2.0f - 2.0f);

    bool userClose = false; // 底部「关闭」按钮 / Esc（用户主动关闭：先自动应用）
    ImGui::BeginChild("##invBody", ImVec2(0.0f, bodyH), ImGuiChildFlags_None, ImGuiWindowFlags_None);
    {
        // ---- 同步选中 / 槽位映射 ----
        SlotMap map = buildSlotMap(*g.list, g.slotCount);
        syncSelection(map);
        map = buildSlotMap(*g.list, g.slotCount);

        float const bodyW   = std::max(200.0f, ImGui::GetContentRegionAvail().x);
        float const pad     = 10.0f;
        ImVec2 const bodyOrigin = ImGui::GetCursorPos();
        float const left    = bodyOrigin.x + pad;
        float const top     = bodyOrigin.y + pad;
        float const contentW = std::max(200.0f, bodyW - pad * 2.0f - 6.0f);

        // ---- 布局 ----
        // 是否并排（网格左 + 字段右）按弹窗正文可用宽度决定（用滚动条出现前的宽度，避免滚动条一出现
        // 就在“并排 / 上下”之间来回跳）。窄窗口（或小屏）退回上下排列，正文可滚动。
        int const rows = (g.kind == Kind::Inventory) ? 4 : 3;
        float const outerContentW = std::max(200.0f, availW - pad * 2.0f - 6.0f);
        bool      wide = outerContentW >= 650.0f;
        float const cellGap = 4.0f;
        float       cell = 50.0f;
        float       gridW = 0.0f;
        float       fieldW = 0.0f;
        float const fieldGap = 12.0f;
        if (wide) {
            fieldW = std::clamp(contentW * 0.36f, 256.0f, 380.0f);
            float const gridAvail = contentW - fieldW - fieldGap;
            cell = std::clamp(std::floor((gridAvail - 8.0f * cellGap) / 9.0f), 40.0f, 58.0f);
            gridW = 9.0f * cell + 8.0f * cellGap;
            fieldW = contentW - gridW - fieldGap;
            if (fieldW < 222.0f) wide = false;
        }
        if (!wide) {
            cell = std::clamp(std::floor((contentW - 8.0f * cellGap) / 9.0f), 40.0f, 58.0f);
            gridW = 9.0f * cell + 8.0f * cellGap;
            fieldW = contentW;
        }
        float const hotbarGap = (g.kind == Kind::Inventory) ? 14.0f : 0.0f;
        float const gridH = (g.kind == Kind::Inventory)
                              ? (3.0f * cell + 2.0f * cellGap + hotbarGap + cell)
                              : (3.0f * cell + 2.0f * cellGap);
        float const fsScaleForFields = std::max(1.0f, ImGui::GetFontSize() / 20.0f);
        float const fieldsMinH = 334.0f * fsScaleForFields;
        float const fieldsH = wide ? std::max(gridH, fieldsMinH) : fieldsMinH;

        // 顶部提示文字（重复 / 越界 / 非法条目）
        std::string warnText;
        {
            std::string w;
            auto        addPart = [&w](std::string const& part) {
                if (!w.empty()) w += "；";
                w += part;
            };
            if (map.duplicateEntries > 0) {
                addPart("有 " + std::to_string(map.duplicateEntries) + " 个重复槽位条目（每槽仅显示第一个）");
            }
            if (map.overflow > 0) addPart(std::to_string(map.overflow) + " 个条目的 Slot 越界或无效（未显示）");
            if (map.invalid > 0) addPart(std::to_string(map.invalid) + " 个条目不是 Compound（已忽略）");
            if (map.missingSlotUsed > 0) addPart(std::to_string(map.missingSlotUsed) + " 个条目缺少 Slot（已按列表下标归位）");
            if (!w.empty()) warnText = "注意：" + w;
        }

        float const headerH   = ImGui::GetTextLineHeight() + 4.0f;
        float const warnH     = warnText.empty() ? 0.0f : (ImGui::CalcTextSize(warnText.c_str(), nullptr, false, contentW).y + 4.0f);
        float const row1Y     = top + headerH + warnH;
        float const gridY     = row1Y;
        float const fieldsX   = wide ? (left + gridW + fieldGap) : left;
        float const fieldsY   = wide ? row1Y : (row1Y + gridH + 8.0f);
        // tag 区标题仅保留一行（display / ench / Unbreakable / Damage 可悬停看说明）；其余提示收进悬停 / (?) 浮层
        float const tagLabelH = frameH + 8.0f;
        float const tagLabelY = wide ? (row1Y + std::max(gridH, fieldsH) + 10.0f) : (row1Y + gridH + 8.0f + fieldsH + 10.0f);
        float const splitterH = 14.0f; // tag 编辑区下沿的高度拖拽分隔条
        float const tagY      = tagLabelY + tagLabelH;
        float const tagH      = std::clamp(g.tagHeight, UiTheme::kMinInvTagHeight, UiTheme::kMaxInvTagHeight);

        // 占位：撑开正文滚动区域（含底部拖拽条）
        float const reserveH = (tagY - top) + tagH + splitterH + pad;
        ImGui::SetCursorPos(ImVec2(left, top));
        ImVec2 const gridOriginScreen = ImGui::GetCursorScreenPos(); // (left,top) 对应的屏幕坐标（含滚动偏移）
        ImGui::Dummy(ImVec2(contentW, std::max(1.0f, reserveH)));

        // 网格用 DrawList 自绘：把窗口内坐标 (x,y) 换算成屏幕坐标；否则会画到窗口外（左上角）导致网格不可见
        auto const toScreen = [&](float x, float y) -> ImVec2 {
            return ImVec2(gridOriginScreen.x + (x - left), gridOriginScreen.y + (y - top));
        };

        auto const rowY = [&](int rr) -> float {
            if (g.kind == Kind::Inventory && rr == 3) return gridY + 3.0f * cell + 2.0f * cellGap + hotbarGap;
            return gridY + static_cast<float>(rr) * (cell + cellGap);
        };
        auto const rowBase = [&](int rr) -> int {
            if (g.kind == Kind::Inventory) return rr < 3 ? (9 + rr * 9) : 0;
            return rr * 9;
        };

        // ---- 顶部信息行 ----
        ImGui::SetCursorPos(ImVec2(left, top));
        {
            int occupied = 0;
            for (SlotView const& sv : map.slots) {
                if (sv.listIndex >= 0) ++occupied;
            }
            std::string line = "路径：" + (g.path.empty() ? std::string("(未命名)") : g.path);
            line += (g.kind == Kind::Inventory) ? "　·　36 格（背包 27 + 快捷栏 9）" : "　·　27 格";
            line += "　·　已用 " + std::to_string(occupied) + " 格";
            line = elideToWidth(line, contentW);
            ImGui::PushStyleColor(ImGuiCol_Text, th.mutedText());
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
        }
        if (!warnText.empty()) {
            ImGui::SetCursorPos(ImVec2(left, top + headerH));
            ImGui::PushStyleColor(ImGuiCol_Text, th.warnText());
            ImGui::PushTextWrapPos(left + contentW);
            ImGui::TextUnformatted(warnText.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }

        // ---- 字段编辑区（先画：其输入框先消费本帧按键 / 点击，网格随后处理点击） ----
        ImGui::SetCursorPos(ImVec2(fieldsX, fieldsY));
        ImGui::PushID("invFields");
        ImGui::BeginChild("##invItemEditor", ImVec2(fieldW, fieldsH), ImGuiChildFlags_Borders, ImGuiWindowFlags_None);
        {
            bool const hasItem = g.workingIndex >= 0;
            std::string const shownId = [&]() {
                std::string s = trimCopy(g.idBuf);
                if (s.empty()) s = g.baseId;
                return s;
            }();
            std::string const zh = hasItem ? zhForItem(shownId) : std::string();

            // 大图标 + 名称 / ID
            {
                if (hasItem) {
                    ImTextureID const tex = !shownId.empty() ? assets::itemIcon(shownId) : static_cast<ImTextureID>(0);
                    assets::iconWidget(tex, 54.0f);
                } else {
                    // 空槽位：什么都不画（不再显示 ∅ / 问号；只保留占位保持布局）
                    ImGui::Dummy(ImVec2(54.0f, 54.0f));
                }
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::BeginGroup();
                if (!hasItem) {
                    ImGui::TextUnformatted("空槽位");
                    ImGui::TextDisabled("Slot %d", g.selectedSlot);
                } else {
                    if (!zh.empty()) ui::Text("%s", zh.c_str());
                    else ui::TextDisabled("（未知物品 / 缺少中文名）");
                    ui::TextDisabled("%s", shownId.empty() ? "(空 ID)" : shownId.c_str());
                }
                ImGui::EndGroup();
            }

            // 状态 / 未应用修改提示：重新开始编辑后不再显示上一次的“已应用”等成功提示（错误保留）。
            bool const dirtyNow = hasItem && workingDirtyNow();
            if (dirtyNow && !g.statusError) g.status.clear();
            if (!g.status.empty()) {
                ImVec4 const c = g.statusError ? th.errText() : th.okText();
                ui::TextColored(c, "%s", g.status.c_str());
            }
            if (dirtyNow) {
                ui::TextColored(th.warnText(), "● 有未应用的修改（切换槽位 / 关闭时会自动应用）");
            }

            if (!hasItem) {
                // ---------------- 空槽位：添加物品 ----------------
                ImGui::Spacing();
                ImGui::TextUnformatted("添加物品");
                ImGui::SetNextItemWidth(-FLT_MIN);
                suggest::preInputKeys("inv.add.id"); // 浮层打开时先认领 ↑↓/Tab/滚轮
                bool const idChanged = ui::InputTextWithHint("##invAddId", "输入 ID / 拼音首字母 / 简称搜索…", g.addIdBuf, sizeof(g.addIdBuf));
                suggest::Result const sr = suggest::draw("inv.add.id", g.addIdBuf, sizeof(g.addIdBuf), suggest::Kind::Item);
                if (sr.applied || idChanged) {
                    if (g.statusError) {
                        g.status.clear();
                        g.statusError = false;
                    }
                }
                if (sr.applied) {
                    // 候选已写入 addIdBuf；用户再点「添加到槽位」即可（不自动添加，避免误加）。
                    g.status.clear();
                    g.statusError = false;
                }
                bool const canAdd = trimCopy(g.addIdBuf).size() > 0;
                ImGui::BeginDisabled(!canAdd);
                bool const doAdd = ui::Button("添加到槽位##invAdd");
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    hints::tooltip(
                        "把输入 / 选中的物品 ID 添加到当前空槽位（默认数量 1、元数据 0），添加前会自动记录撤销快照。\n"
                        "搜索：ID 子串 / 拼音首字母（如 cfk → 草方块）/ 全拼（caofangkuai）/ 旧 ID 与简称重定向（如 grass → grass_block、tallgrass → short_grass、shitou → stone）。\n"
                        "输入框为空时会显示常用物品；上下键选择、Tab 确认、Enter 或鼠标点击候选可套用，再点「添加到槽位」。\n"
                        "也可直接输入任意 ID（含模组 / 自定义物品），不必来自列表。"
                    );
                }
                if (doAdd) addItemToSelectedSlot(pushUndo, markDirty);
                // 搜索用法与数量 / 元数据范围说明都在悬停提示里（不占额外行）
            } else {
                // ---------------- 有物品：字段编辑 ----------------
                ImGui::Spacing();
                ImGui::TextUnformatted("物品 ID（Name）");
                ImGui::SetNextItemWidth(-FLT_MIN);
                suggest::preInputKeys("inv.item.id"); // 浮层打开时先认领 ↑↓/Tab/滚轮
                bool const idChanged = ui::InputTextWithHint("##invItemId", "minecraft:...", g.idBuf, sizeof(g.idBuf));
                suggest::Result const sr = suggest::draw("inv.item.id", g.idBuf, sizeof(g.idBuf), suggest::Kind::Item);
                if (sr.applied || idChanged) {
                    if (g.statusError) {
                        g.status.clear();
                        g.statusError = false;
                    }
                }

                {
                    // 每行一个字段（标签 + 填满剩余宽度的输入框）：窄字段面板下也不会被裁切
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted("数量");
                    if (ImGui::IsItemHovered()) hints::tooltip("物品在单个槽位里的堆叠数量（1–255；超出会按范围修正）。");
                    ImGui::SameLine(0.0f, 6.0f);
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ui::InputInt("##invCount", &g.count, 1, 10);
                    if (ImGui::IsItemHovered()) hints::tooltip("物品数量：1–255（超出会按范围修正）。");
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted("元数据");
                    if (ImGui::IsItemHovered()) hints::tooltip(kMetaTip);
                    ImGui::SameLine(0.0f, 6.0f);
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ui::InputInt("##invDamage", &g.damage, 1, 100);
                    if (ImGui::IsItemHovered()) hints::tooltip(kMetaTip);
                }

                bool const dirty = workingDirtyNow();
                ImGui::Spacing();
                ImGui::BeginDisabled(!dirty);
                UiTheme::pushAccentButton();
                bool const doApply = ui::Button("应用修改##invApply");
                UiTheme::popAccentButton();
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    hints::tooltip(
                        "把当前字段与 tag 修改写回物品条目（先记录撤销快照，再标记 NBT 已修改）。\n"
                        "注意：仅修改当前内存中的 NBT 树；要作用于世界，请在 NBT 页执行「写入」。"
                    );
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!dirty);
                bool const doReset = ui::Button("重置##invReset");
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    hints::tooltip("放弃未应用的修改，重新载入当前物品的数据（含 tag 树）。");
                }
                ImGui::SameLine();
                bool const doDelete = ui::Button("删除物品##invDelete");
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    hints::tooltip("从列表中移除该物品条目（先记录撤销快照）；未应用的字段修改会一并丢弃。");
                }

                if (doApply) {
                    applyWorking(pushUndo, markDirty);
                } else if (doReset) {
                    resetWorking();
                } else if (doDelete) {
                    deleteSelectedItem(pushUndo, markDirty);
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopID();

        // ---- tag 编辑区标题（整行宽；内嵌 NbtTreeView） ----
        ImGui::SetCursorPos(ImVec2(left, tagLabelY));
        {
            // 提示词 display / ench / Unbreakable / Damage：各自独立悬停 tooltip + 动画加粗/下划线；
            // 按住 Ctrl 双击左键把对应标签快速添加到 tag 根（已存在则不覆盖）。
            // 其余说明（Damage 元数据区别、Ctrl 快捷添加、空槽位、tag 非 Compound 等）都收进悬停提示 / (?) 浮层，避免界面堆字。
            ImVec2 const scr0 = ImGui::GetCursorScreenPos();
            ImDrawList* dl     = ImGui::GetWindowDrawList();
            ImFont*     font   = ImGui::GetFont();
            float const fs     = ImGui::GetFontSize();
            float const lh     = ImGui::GetTextLineHeight();
            float const X0     = scr0.x;
            float const y1     = scr0.y + (frameH - lh) * 0.5f;
            ImU32 const colText   = ImGui::GetColorU32(ImGuiCol_Text);
            ImU32 const colMuted  = ImGui::GetColorU32(th.mutedText());
            ImVec4 const mutedCol = th.mutedText();
            ImU32 const  colSep   = ImGui::ColorConvertFloat4ToU32(ImVec4(mutedCol.x, mutedCol.y, mutedCol.z, mutedCol.w * 0.78f));
            ImU32 const colAccent = th.accentU32(1.0f);

            struct HintWord {
                char const* text;
                char const* tip;
            };
            HintWord const words[4] = {
                {"display",
                 "display（显示属性）\n物品的显示数据：Name 显示名称、Lore 描述文本、附魔光效等。\nCtrl + 双击左键：在 tag 根快速添加 display（空 Compound；已存在则不覆盖）。"},
                {"ench",
                 "ench（附魔列表）\n物品附魔条目列表（List<Compound>，每条含 id 魔咒ID、lvl 等级，均为 Short）。\n编辑 id 时会像编辑物品 Name 一样弹出魔咒列表（参照 Wiki；可按 ID / 拼音首字母 / 全拼 / 标识符筛选，上下键选择、Tab/Enter 确认）。\nCtrl + 双击左键：若 ench 不存在则创建并加入 1 条附魔条目（默认 id=0 保护 / lvl=1）；若已存在则向 ench 内再追加 1 条（不覆盖原条目）。"},
                {"Unbreakable",
                 "Unbreakable（不可破坏）\nByte 标签；为 1 时物品不会消耗耐久度。\nCtrl + 双击左键：在 tag 根快速添加 Unbreakable = 1。"},
                {"Damage",
                 "Damage（损坏值）\n物品已消耗的耐久度（Int；0 = 全新，数值越大越接近损坏）。\n注意：物品栏字段 Damage 是元数据，不是损坏值；tag 内的 Damage 才是损坏值。\nCtrl + 双击左键：在 tag 根快速添加 Damage = 0（可在树中修改）。"},
            };
            char const* const kFullHint =
                "物品的附加 NBT 数据（tag）：显示名称 / 描述、附魔、耐久、自定义模型等。\n"
                "悬停带下划线的词可看说明；按住 Ctrl 双击左键可快速把 display / Unbreakable / Damage 添加到 tag 根（已存在则不覆盖）；\n"
                "Ctrl + 双击 ench 会创建 ench 或向其中追加 1 条附魔条目（Compound，含 id=0 保护 / lvl=1 两个 Short 标签）。\n"
                "编辑附魔 id 时弹出魔咒列表（参照 Wiki；支持数字 / 拼音首字母 / 全拼 / 标识符筛选）。\n"
                "使用现有 NBT 树编辑：搜索、中文注解、行内编辑、右键菜单（添加子标签 / 复制粘贴 / 删除等）、数值框滚轮均可用；\n"
                "Ctrl+Z 等全局快捷键在弹窗内可能不生效，请用工具栏撤销 / 重做或右键菜单。\n"
                "修改后点「应用修改」或切换槽位 / 关闭时自动写回；tag 为空则删除 tag 字段。\n"
                "提示：物品栏的 Damage 是元数据（数据值），不是损坏值；损坏值在 tag 内的 Damage（Int，0 = 全新）。\n"
                "空槽位没有可编辑的 tag；tag 编辑区高度可拖动下沿分隔条调整（120–600 px，双击恢复 260）。";

            char const* const kPrefix1 = "物品 tag（附加数据）：";
            char const* const kSuffix1 = "等；悬停看说明，Ctrl+双击快速添加";
            char const* const kSep     = " / ";
            float const pre1W  = ImGui::CalcTextSize(kPrefix1).x;
            float const suf1W  = ImGui::CalcTextSize(kSuffix1).x;
            float const sepW   = ImGui::CalcTextSize(kSep).x;
            float const helpW  = ImGui::CalcTextSize("(?)").x;
            float const warnW  = ImGui::CalcTextSize("(!)").x;

            ImVec2      wmin[4], wmax[4];
            float       wx[4] = {0, 0, 0, 0};
            float       wy[4] = {0, 0, 0, 0};
            float       x1 = X0 + pre1W + 2.0f;
            for (int i = 0; i < 4; ++i) {
                float const w = ImGui::CalcTextSize(words[i].text).x;
                wx[i] = x1; wy[i] = y1;
                wmin[i] = ImVec2(x1, y1); wmax[i] = ImVec2(x1 + w, y1 + lh);
                x1 += w + 6.0f;
                if (i < 3) x1 += sepW;
            }
            float const suffix1X = x1 + 2.0f;
            float const helpX    = suffix1X + suf1W + 8.0f;
            ImVec2 const helpMin(helpX, y1), helpMax(helpX + helpW, y1 + lh);
            float const  warnX = helpX + helpW + 8.0f;
            ImVec2 const warnMin(warnX, y1), warnMax(warnX + warnW, y1 + lh);

            ImVec2 const mouse      = ImGui::GetIO().MousePos;
            bool const   winHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            auto inRect = [&](ImVec2 mn, ImVec2 mx) { return mouse.x >= mn.x && mouse.x <= mx.x && mouse.y >= mn.y && mouse.y <= mx.y; };
            int  hoveredWord = -1;
            if (winHovered) {
                for (int i = 0; i < 4; ++i) {
                    if (inRect(wmin[i], wmax[i])) {
                        hoveredWord = i;
                        break;
                    }
                }
            }
            bool const helpHovered = winHovered && inRect(helpMin, helpMax);
            bool const warnHovered = g.tagNonCompound && winHovered && inRect(warnMin, warnMax);
            ImGuiIO& io = ImGui::GetIO();
            if (hoveredWord >= 0 && io.KeyCtrl && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                bool const added = g.tagTree.quickAddTag(words[hoveredWord].text);
                if (added) {
                    if (g.statusError) {
                        g.status.clear();
                        g.statusError = false;
                    }
                    diag::log("InventoryEditor: quick-add tag %s (Ctrl+double-click)", words[hoveredWord].text);
                }
            }

            // 悬停加粗动画（0..1 平滑）：关闭界面动画时直接到位
            float const dtAnim = std::clamp(io.DeltaTime, 0.0f, 0.05f);
            float const kAnim  = th.animations() ? (1.0f - std::exp(-dtAnim * 16.0f)) : 1.0f;
            for (int i = 0; i < 4; ++i) {
                float const target = (i == hoveredWord) ? 1.0f : 0.0f;
                g.hintHover[i] += (target - g.hintHover[i]) * kAnim;
                if (g.hintHover[i] < 0.002f) g.hintHover[i] = 0.0f;
            }
            auto drawWordAt = [&](int i) {
                float const  e = g.hintHover[i];
                ImVec4 const muted = th.mutedText();
                ImVec4 const acc   = th.accent();
                ImVec4 const mixed(muted.x + (acc.x - muted.x) * e, muted.y + (acc.y - muted.y) * e,
                                   muted.z + (acc.z - muted.z) * e, muted.w + (acc.w - muted.w) * e);
                ImU32 const  c   = ImGui::ColorConvertFloat4ToU32(mixed);
                float const  w   = wmax[i].x - wmin[i].x;
                float const  x   = wx[i];
                float const  y   = wy[i];
                if (e > 0.01f) {
                    dl->AddRectFilled(ImVec2(x - 3.0f, y - 1.0f), ImVec2(x + w + 3.0f, y + lh + 2.0f), th.accentU32(0.10f * e), 3.0f);
                }
                dl->AddText(font, fs, ImVec2(x, y), c, words[i].text);
                if (e > 0.02f) {
                    dl->AddText(font, fs, ImVec2(x + 0.85f * e, y), c, words[i].text);
                    dl->AddText(font, fs, ImVec2(x, y + 0.35f * e), c, words[i].text);
                }
                ImU32 const ul = ImGui::ColorConvertFloat4ToU32(ImVec4(acc.x, acc.y, acc.z, 0.32f + 0.60f * e));
                dl->AddLine(ImVec2(x, y + lh + 1.5f), ImVec2(x + w, y + lh + 1.5f), ul, 1.2f + 0.7f * e);
            };

            dl->AddText(font, fs, ImVec2(X0, y1), colText, kPrefix1);
            for (int i = 0; i < 4; ++i) {
                drawWordAt(i);
                if (i < 3) dl->AddText(font, fs, ImVec2(wmax[i].x + 6.0f, y1), colSep, kSep);
            }
            dl->AddText(font, fs, ImVec2(suffix1X, y1), colMuted, kSuffix1);
            if (helpHovered) {
                dl->AddRectFilled(ImVec2(helpMin.x - 3.0f, helpMin.y - 1.0f), ImVec2(helpMax.x + 3.0f, helpMax.y + 2.0f), th.accentU32(0.16f), 3.0f);
            }
            dl->AddText(font, fs, ImVec2(helpX, y1), helpHovered ? colAccent : colMuted, "(?)");
            if (g.tagNonCompound) {
                ImU32 const wc = ImGui::ColorConvertFloat4ToU32(th.warnText());
                if (warnHovered) {
                    dl->AddRectFilled(ImVec2(warnMin.x - 3.0f, warnMin.y - 1.0f), ImVec2(warnMax.x + 3.0f, warnMax.y + 2.0f), ImGui::ColorConvertFloat4ToU32(ImVec4(th.warnText().x, th.warnText().y, th.warnText().z, 0.16f)), 3.0f);
                }
                dl->AddText(font, fs, ImVec2(warnX, y1), wc, "(!)");
            }

            // 悬停提示：每个词独立 tooltip；(!) 显示 tag 非 Compound 警告；其余区域 / (?) 显示完整说明
            if (hoveredWord >= 0) hints::tooltip(words[hoveredWord].tip);
            else if (warnHovered) hints::tooltip("该物品原有 tag 不是 Compound；此处以空 tag 载入，只有编辑并应用后才会替换为 Compound。");
            else if (helpHovered) hints::tooltip(kFullHint);
        }
        ImGui::SetCursorPos(ImVec2(left, tagY));
        ImGui::BeginChild("##invTagTree", ImVec2(contentW, tagH), ImGuiChildFlags_Borders, ImGuiWindowFlags_None);
        {
            if (g.workingIndex < 0) {
                ImGui::TextDisabled("（空槽位：添加物品后可编辑 tag）");
            } else {
                g.tagTree.draw();
            }
        }
        ImGui::EndChild();

        // ---- tag 编辑区下沿拖拽分隔条（拖动调整高度；双击恢复 260；写入 ui.json invTagHeight）----
        {
            ImGui::SetCursorPos(ImVec2(left, tagY + tagH));
            ImGui::InvisibleButton("##invTagSplitter", ImVec2(contentW, splitterH));
            bool const hovered = ImGui::IsItemHovered();
            bool const active  = ImGui::IsItemActive();
            if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            bool changed = false;
            if (active) {
                float const dy = ImGui::GetIO().MouseDelta.y;
                if (dy != 0.0f) {
                    float const nv = std::clamp(g.tagHeight + dy, UiTheme::kMinInvTagHeight, UiTheme::kMaxInvTagHeight);
                    if (nv != g.tagHeight) {
                        g.tagHeight = nv;
                        th.settings().invTagHeight = nv;
                        changed = true;
                    }
                }
            }
            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                g.tagHeight = UiTheme::kDefaultInvTagHeight;
                th.settings().invTagHeight = g.tagHeight;
                changed = true;
            }
            if (changed) th.commit();
            ImDrawList* dlS = ImGui::GetWindowDrawList();
            ImVec2 const p0 = ImGui::GetItemRectMin();
            ImVec2 const p1 = ImGui::GetItemRectMax();
            float const cx = (p0.x + p1.x) * 0.5f;
            float const cy = (p0.y + p1.y) * 0.5f;
            ImVec4 const mc = th.mutedText();
            ImU32 const  col = active ? th.accentU32(1.0f)
                              : (hovered ? th.accentU32(0.90f) : ImGui::ColorConvertFloat4ToU32(ImVec4(mc.x, mc.y, mc.z, mc.w * 0.55f)));
            float const halfW = (hovered || active) ? 30.0f : 22.0f;
            dlS->AddRectFilled(ImVec2(cx - halfW, cy - 1.5f), ImVec2(cx + halfW, cy + 1.5f), col, 1.5f);
            dlS->AddRectFilled(ImVec2(cx - halfW * 0.55f, cy - 5.5f), ImVec2(cx + halfW * 0.55f, cy - 3.5f), col, 1.0f);
            dlS->AddRectFilled(ImVec2(cx - halfW * 0.55f, cy + 3.5f), ImVec2(cx + halfW * 0.55f, cy + 5.5f), col, 1.0f);
            if (hovered && !active) {
                hints::tooltip("拖动调整 tag 编辑区高度（下沿；120–600 px）；双击恢复默认 260；高度保存到 ui.json 的 invTagHeight。");
            }
        }

        // ---- 网格（最后绘制：此前的字段 / tag 输入框已先行处理本帧点击，避免“点格子时输入框仍激活”的丢点击问题） ----
        SlotMap gridMap = buildSlotMap(*g.list, g.slotCount);
        syncSelection(gridMap);
        gridMap = buildSlotMap(*g.list, g.slotCount);

        int hoveredSlot = -1;
        int clickedSlot = -1;
        ImGui::PushID("invGrid");
        for (int rr = 0; rr < rows; ++rr) {
            float const ry   = rowY(rr);
            int const   base = rowBase(rr);
            for (int c = 0; c < 9; ++c) {
                int const   slot = base + c;
                float const cx   = left + static_cast<float>(c) * (cell + cellGap);
                ImGui::SetCursorPos(ImVec2(cx, ry));
                ImGui::PushID(slot);
                bool const pressed = ImGui::InvisibleButton("##cell", ImVec2(cell, cell));
                // 悬停：允许在输入框激活时仍显示悬停高亮 / 提示（点击仍由 InvisibleButton 在失焦帧处理）。
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) hoveredSlot = slot;
                if (pressed) clickedSlot = slot;
                ImGui::PopID();
            }
        }
        ImGui::PopID();

        if (clickedSlot >= 0 && clickedSlot != g.selectedSlot) {
            if (!selectSlot(clickedSlot, pushUndo, markDirty)) {
                // 自动应用失败：保持原选中（错误提示会在下一帧字段区显示）。
                clickedSlot = -1;
            } else {
                hoveredSlot = clickedSlot;
            }
        } else if (clickedSlot >= 0) {
            hoveredSlot = clickedSlot;
        }

        // ---- 网格绘制 ----
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImU32 const accentU = th.accentU32(1.0f);
        ImU32 const warnU   = ImGui::GetColorU32(th.warnText());
        ImFont*     font    = ImGui::GetFont();
        float const baseFs  = ImGui::GetFontSize();

        if (g.kind == Kind::Inventory) {
            float const fs = std::max(11.0f, baseFs * 0.62f);
            dl->AddText(
                font,
                fs,
                toScreen(left + 2.0f, gridY + 3.0f * cell + 2.0f * cellGap + 1.0f),
                ImGui::GetColorU32(th.mutedText()),
                "快捷栏"
            );
        }

        for (int rr = 0; rr < rows; ++rr) {
            float const ry   = rowY(rr);
            int const   base = rowBase(rr);
            for (int c = 0; c < 9; ++c) {
                int const   slot = base + c;
                float const cx   = left + static_cast<float>(c) * (cell + cellGap);
                ImVec2 const pMin = toScreen(cx, ry);
                ImVec2 const pMax = toScreen(cx + cell, ry + cell);
                SlotView const& v   = gridMap.slots[static_cast<size_t>(slot)];
                bool const      has = v.listIndex >= 0;
                bool const      sel = (slot == g.selectedSlot);
                bool const      hov = (slot == hoveredSlot);

                ImU32 const bg = sel ? th.accentU32(0.16f)
                                     : (hov ? ImGui::GetColorU32(ImGuiCol_FrameBgHovered, 0.60f)
                                            : ImGui::GetColorU32(ImGuiCol_FrameBg, 0.35f));
                dl->AddRectFilled(pMin, pMax, bg, 5.0f);
                ImU32 const border = sel ? accentU : (hov ? th.accentU32(0.70f) : ImGui::GetColorU32(ImGuiCol_Border, 0.85f));
                dl->AddRect(pMin, pMax, border, 5.0f, 0, sel ? 2.2f : 1.0f);
                if (!has) continue; // 空槽位：只保留格子底色/边框，不画图标或占位符号

                // 物品图标（游戏内贴图；0 → 占位）；图标区约 32–36px，随格子缩放
                ImTextureID const tex    = v.name.empty() ? static_cast<ImTextureID>(0) : assets::itemIcon(v.name);
                float const       iconSide = std::clamp(cell - 10.0f, 28.0f, 36.0f);
                float const       inset    = (cell - iconSide) * 0.5f;
                assets::drawIcon(
                    dl,
                    tex,
                    ImVec2(pMin.x + inset, pMin.y + inset),
                    ImVec2(pMax.x - inset, pMax.y - inset),
                    4.0f,
                    0,
                    true
                );

                // 重复槽位角标
                if (v.dupCount > 1) {
                    ImVec2 const cc(pMax.x - 9.0f, pMin.y + 9.0f);
                    dl->AddCircleFilled(cc, 7.0f, warnU, 12);
                    float const fs = std::max(10.0f, baseFs * 0.58f);
                    ImVec2 const ts = font->CalcTextSizeA(fs, 1e9f, 0.0f, "!");
                    dl->AddText(font, fs, ImVec2(cc.x - ts.x * 0.5f, cc.y - ts.y * 0.5f), IM_COL32(24, 24, 24, 255), "!");
                }

                // 数量角标（右下角）
                {
                    char cnt[16];
                    std::snprintf(cnt, sizeof(cnt), "%d", v.count);
                    float const fs = std::max(11.0f, baseFs * 0.66f);
                    ImVec2 const ts = font->CalcTextSizeA(fs, 1e9f, 0.0f, cnt);
                    float const bw = ts.x + 8.0f;
                    float const bh = ts.y + 2.0f;
                    ImVec2 const bMin(pMax.x - bw - 3.0f, pMax.y - bh - 3.0f);
                    dl->AddRectFilled(bMin, ImVec2(bMin.x + bw, bMin.y + bh), IM_COL32(0, 0, 0, 150), 3.0f);
                    dl->AddText(font, fs, ImVec2(bMin.x + 4.0f, bMin.y + 1.0f), IM_COL32(255, 255, 255, 240), cnt);
                }
            }
        }

        // ---- 悬停提示 ----
        if (hoveredSlot >= 0 && hoveredSlot < static_cast<int>(gridMap.slots.size())) {
            SlotView const& v = gridMap.slots[static_cast<size_t>(hoveredSlot)];
            std::string     tip;
            if (v.listIndex >= 0) {
                std::string const zh = zhForItem(v.name);
                if (!zh.empty()) tip += zh + "\n";
                tip += "ID: " + (v.name.empty() ? std::string("（空）") : v.name) + "\n";
                tip += "数量: " + std::to_string(v.count) + " · 元数据: " + std::to_string(v.damage) + "\n";
                tip += "Slot: " + std::to_string(hoveredSlot);
                if (v.dupCount > 1) {
                    tip += "\n注意：该槽位有 " + std::to_string(v.dupCount) + " 个重复条目，仅显示第一个；删除后可显示下一个。";
                }
                if (!v.hasName) tip += "\n注意：该物品缺少 Name 字段。";
                if (v.hasTag) tip += "\n含 tag 附加数据。";
            } else {
                tip = "空槽位（Slot " + std::to_string(hoveredSlot) + "）\n左键选中后可添加物品。";
            }
            hints::tooltip(tip.c_str());
        }
    }
    ImGui::EndChild(); // ##invBody

    // ---- 底部栏：左下角 Slot 值 + 物品名 / ID；右侧「关闭」 ----
    ImGui::Separator();
    {
        SlotMap const footerMap = buildSlotMap(*g.list, g.slotCount);
        SlotView const* sv = (g.selectedSlot >= 0 && g.selectedSlot < static_cast<int>(footerMap.slots.size()))
                               ? &footerMap.slots[static_cast<size_t>(g.selectedSlot)]
                               : nullptr;
        bool const has = sv && sv->listIndex >= 0;

        float const rowAvail = ImGui::GetContentRegionAvail().x;
        float const btnW     = ui::buttonWidthOf("关闭##invClose");

        char      pill[48];
        std::snprintf(pill, sizeof(pill), "Slot: %d", g.selectedSlot >= 0 ? g.selectedSlot : 0);
        ImVec2 const pillTs = ImGui::CalcTextSize(pill);
        float const  pillW  = pillTs.x + 22.0f;
        float const  textAvail = std::max(40.0f, rowAvail - pillW - 10.0f - btnW - 18.0f);

        std::string leftText;
        if (has) {
            std::string const zh = zhForItem(sv->name);
            if (zh.empty()) leftText = sv->name.empty() ? std::string("（缺少 Name）") : sv->name;
            else leftText = sv->name.empty() ? zh : (zh + "  " + sv->name);
        } else {
            leftText = "空槽位";
        }
        leftText = elideToWidth(leftText, textAvail);

        // Slot 胶囊
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 const p = ImGui::GetCursorScreenPos();
            float const  h = frameH;
            dl->AddRectFilled(p, ImVec2(p.x + pillW, p.y + h), th.accentU32(0.95f), h * 0.5f);
            dl->AddText(ImVec2(p.x + 11.0f, p.y + (h - pillTs.y) * 0.5f), ImGui::GetColorU32(th.accentText()), pill);
            ImGui::Dummy(ImVec2(pillW, h));
        }
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::AlignTextToFramePadding();
        if (has) {
            ImGui::TextUnformatted(leftText.c_str());
        } else {
            ImGui::TextDisabled("%s", leftText.c_str());
        }

        // 右侧关闭按钮
        ImGui::SameLine();
        {
            float const rem = ImGui::GetContentRegionAvail().x;
            if (rem > btnW) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + rem - btnW);
        }
        if (ui::Button("关闭##invClose")) userClose = true;
        if (ImGui::IsItemHovered()) {
            hints::tooltip("关闭物品栏编辑；有未应用的修改时会先自动应用并记录撤销快照。");
        }
    }

    // ---- 关闭：用户关闭（自动应用）/ Esc → 先淡出再真正关闭 ----
    bool closeNow = false;
    if (g.fadingOut) {
        float const t = std::chrono::duration<float>(now - g.fadeStart).count() / 0.16f;
        if (t >= 1.0f) closeNow = true;
    }
    auto tryUserClose = [&]() {
        if (g.fadingOut || closeNow) return;
        if (g.workingIndex >= 0 && workingDirtyNow()) {
            if (!applyWorking(pushUndo, markDirty)) return; // 应用失败：保持打开，错误显示在字段区（下一帧）
        }
        if (anim) {
            g.fadingOut = true;
            g.fadeStart = now;
            g.animStarted = true;
        } else {
            closeNow = true;
        }
    };
    if (!g.fadingOut) {
        if (userClose) tryUserClose();
        bool const escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (!closeNow && !g.fadingOut && escPressed && !textWasActive && !nestedPopupPrev) {
            // 输入框激活时 Esc 归输入框 / 补全浮层；嵌套弹窗打开时 Esc 先关嵌套弹窗。
            tryUserClose();
        }
        if (!closeNow && !g.fadingOut) {
            g.nestedPopupPrev = (gctx.OpenPopupStack.Size > myPopupIndex + 1);
        }
    }
    if (closeNow) {
        g.open      = false;
        g.popupOpen = false;
        ImGui::CloseCurrentPopup();
    }
    if (g.fadingOut) ImGui::PopItemFlag();
    ImGui::EndPopup();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    if (closeNow) resetAll();
}

} // namespace bedieditor::inv
