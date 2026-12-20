#pragma once

#include <mc/deps/nbt/CompoundTag.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bedieditor {

// 仿 BedrockMap 的 NBT 树形编辑器：
//   - 类型徽标（C/S/B/I/L/F/D/A）+ 可展开节点 + 计数
//   - 搜索节点（自动展开匹配路径）
//   - 十六进制显示/编辑整数
//   - 叶子节点行内编辑（布尔开关/数字/字符串）
//   - 多选（右键点选 + 按住右键上下拖动刷选）、右键上下文菜单
//     （复制 / 删除 / 粘贴 / 替换 / 导出片段 / 导入片段）
// 持有一份可编辑的 NBT 副本；写回由调用方通过 EditQueue 提交。
class NbtTreeView {
public:
    NbtTreeView() = default;

    // 从 SNBT 载入编辑副本（解析失败返回 false）
    bool loadFromSnbt(std::string_view snbt);
    // 序列化当前副本
    std::string toSnbt() const;
    void        clear();
    bool        loaded() const { return mLoaded; }
    bool        dirty() const { return mDirty; }
    void        clearDirty() { mDirty = false; }

    // 绘制工具栏 + 树（在调用方的子窗口内）
    void draw();

private:
    // 内部剪贴板条目：节点名（列表元素用 "#idx"）+ 值拷贝
    struct ClipEntry {
        std::string        name;
        CompoundTagVariant value;
    };

    // snippets/ 目录下扫描到的片段
    struct SnippetEntry {
        std::filesystem::path path;
        std::string           fileName;    // UTF-8 文件名
        std::string           name;        // 显示名称
        std::string           description; // 说明
        std::string           snbt;
        std::string           error;       // 非空表示格式错误
    };

    // 路径解析结果；列表元素用 elem，复合标签子项用 var
    struct NodeRef {
        CompoundTagVariant* var            = nullptr;
        UniqueTagPtr*       elem           = nullptr;
        CompoundTag*        parentCompound = nullptr;
        ListTag*            parentList     = nullptr;
        std::string         key;
        size_t              index = 0;
        bool                root  = false;

        bool valid() const { return var != nullptr || elem != nullptr || root; }
    };

    void drawNode(std::string const& name, CompoundTagVariant& var, std::string const& path);
    void drawLeaf(std::string const& name, CompoundTagVariant& var, std::string const& path);
    void drawListElements(CompoundTagVariant& var, std::string const& path);
    bool matches(std::string const& name, CompoundTagVariant const& var) const;
    std::string valueSummary(CompoundTagVariant const& var) const;
    void markDirty() {
        mDirty = true;
        ++mDirtyGen;
    }

    // 选中的行：在绘制该行之前做命中判定并画半透明蓝色背景
    void drawRowSelection(std::string const& path);

    // 路径解析 / 上下文目标
    NodeRef resolvePath(std::string const& path);
    bool    resolveInCompound(CompoundTag& comp, std::string_view rest, NodeRef& out);
    bool    resolveInList(ListTag& list, std::string_view rest, NodeRef& out);
    // 上下文目标复合标签：右击 Compound 用自身，否则用父 Compound，空白/根用根。
    // 无法确定时返回 nullptr 并写 whyNot。
    CompoundTag* pasteTarget(std::string& whyNot);
    void         pruneSelection();
    std::vector<std::string> orderedSelection(bool forDelete) const;

    // 上下文菜单操作
    void doCopy();
    void doDelete();
    void doPaste();
    void doReplace();
    bool prepareAddChildTarget();
    bool doAddChild();
    void openExportModal();
    bool doExportSnippet();
    bool doImportSnippet(SnippetEntry const& entry);
    void scanSnippets();

    // 状态提示（工具栏下方红色警告 / 绿色成功）
    void setStatus(bool error, std::string const& msg);
    void warn(std::string const& msg);
    void info(std::string const& msg);

    // 按路径取/建持久的行内编辑缓冲区
    std::vector<char>& bufFor(std::string const& key, std::string const& initial, size_t minSize = 64);
    void eraseBuf(std::string const& key);

    CompoundTag                          mRoot;
    bool                                 mLoaded        = false;
    bool                                 mDirty         = false;
    char                                 mSearch[128]   = {};
    bool                                 mHex           = false;
    int                                  mExpandRequest = 0; // 1=展开全部 -1=折叠全部
    uint64_t                             mDirtyGen      = 0;
    std::unordered_map<uint64_t, std::vector<char>> mBufs;

    // ---- 多选 / 右键 ----
    std::set<std::string>  mSelected;
    std::vector<ClipEntry> mClipboard;
    std::string            mCtxPath;             // 右击行的路径；空 = 根/空白
    bool                   mRightDragActive    = false;
    bool                   mCtxPopupPending    = false;
    bool                   mTreeHovered        = false;
    bool                   mRowHoveredThisFrame = false;
    bool                   mRequestExportModal  = false;
    bool                   mRequestImportModal  = false;
    bool                   mRequestAddChildModal = false;
    bool                   mCloseModals         = false;

    // ---- 添加子标签 ----
    bool        mAddTargetIsList = false;
    std::string mAddTargetDesc;
    int         mAddTypeIdx      = 6; // 默认 String
    char        mAddName[160]    = {};
    char        mAddValue[512]   = {};
    std::string mAddError;

    // ---- 片段 ----
    std::vector<SnippetEntry> mSnippets;
    char                      mExportName[160] = {};
    char                      mExportDesc[512] = {};
    std::string               mExportError;
    std::string               mImportError;

    // ---- 工具栏下方状态行 ----
    std::string mStatus;
    bool        mStatusError = false;
};

} // namespace bedieditor
