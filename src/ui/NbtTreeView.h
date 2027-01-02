#pragma once

#include "ui/NbtAnnotations.h"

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
//   - 数值编辑：滚轮加减（悬停 / 编辑中，Shift 加速；十六进制也可用）；长按 -/+ 连续加速加减
//   - 多选（右键点选 + 按住右键上下拖动刷选）、右键上下文菜单
//     （复制 / 剪切 / 删除 / 粘贴 / 替换 / 导出片段 / 导入片段）
//   - 键盘快捷键：Ctrl+Z 撤销、Ctrl+Y / Ctrl+Shift+Z 重做、Ctrl+C 复制、Ctrl+X 剪切、
//     Ctrl+V 粘贴、Delete 删除（面板聚焦、未在输入文本、无弹窗时生效）
//   - 撤销/重做：每次结构修改（复制/删除/粘贴/替换/添加/导入）与行内编辑前保存快照（最多 50 步）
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
    void        clearDirty() { mDirty = false; mBaselineSnbt = toSnbt(); }

    // 绘制工具栏 + 树（在调用方的子窗口内）
    void draw();
    // 作为嵌入组件使用（如物品栏弹窗内嵌的 tag 树）：不触发全局物品栏弹窗关闭/绘制/入口按钮
    void setEmbedded(bool v) { mEmbedded = v; }
    // 快速向根 Compound 添加常用物品 tag（display / ench / Unbreakable / Damage）；已存在则不覆盖。
    // 会记录撤销快照并标记已修改；调用方负责在应用/关闭时写回。
    bool quickAddTag(std::string const& name);

private:
    // 内部剪贴板条目：节点名（列表元素用 "#idx"）+ 值拷贝
    struct ClipEntry {
        std::string        name;
        CompoundTagVariant value;
    };

    // 粘贴目标：Compound（按 key 写入/覆盖）或 List（向末尾追加元素）
    struct PasteDest {
        CompoundTag* comp = nullptr;
        ListTag*     list = nullptr;
        std::string  desc;
    };

    // 撤销/重做快照（整棵树深拷贝）
    struct Snapshot {
        CompoundTag root;
        std::string label;
    };

    // snippets/ 目录下扫描到的片段
    struct SnippetEntry {
        std::filesystem::path path;
        std::string           fileName;    // UTF-8 文件名
        std::string           name;        // 显示名称
        std::string           description; // 说明
        std::string           snbt;
        std::string           error;       // 非空表示格式错误
        bool                  root = false; // 导出的是“根标签”（无名称 Compound）；导入时需用户填写标签名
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

    void drawRootRow(); // 根标签行（Compound，无名称）：显示/选中/导出根 Compound
    void drawNode(std::string const& name, CompoundTagVariant& var, std::string const& path);
    void drawLeaf(std::string const& name, CompoundTagVariant& var, std::string const& path);
    void drawListElements(CompoundTagVariant& var, std::string const& path);
    // 行内中文注解（参考 MCWiki 基岩版存档格式）；悬停显示详细说明；可在工具栏「中文注解」关闭
    void drawZhAnnotation(std::string const& name, std::string const& path, nbtzh::NodeKind kind);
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
    // 解析粘贴目标（从 contextPath 出发）：
    //   空白/根 → 根 Compound；Compound → 自身；List → 自身（末尾追加）；
    //   叶子/普通值 → 其父 Compound；列表元素 → 自身为 Compound/List 时用自身，否则退回父 List。
    bool resolvePasteDest(std::string const& contextPath, PasteDest& out, std::string& whyNot);
    // 兼容旧调用：仅接受 Compound 目标（导入片段等）
    CompoundTag* pasteTarget(std::string& whyNot);
    void         pruneSelection();
    std::vector<std::string> orderedSelection(bool forDelete) const;

    // 撤销 / 重做
    void pushUndo(std::string const& label); // 修改前保存当前 mRoot 快照；清空重做栈
    void popUndo();                          // 刚 push 但实际未修改时回滚该快照
    bool doUndo();
    bool doRedo();
    void restoreSnapshot(CompoundTag const& root); // 恢复后清理编辑缓存/选择/状态
    void noteInlineActivated();                    // 行内控件刚获得焦点：暂存编辑前快照
    void recordInlineUndo();                       // 行内编辑首次改动：把暂存快照入撤销栈
    void refreshDirtyFromBaseline();               // 撤销/重做后按基线刷新“已修改”标记

    // 上下文菜单操作
    void doCopy();
    void doCut();
    void doDelete();
    void doPaste();
    void doPasteKeyboard();
    void doReplace();
    bool prepareAddChildTarget();
    bool doAddChild();
    void openExportModal();
    bool doExportSnippet();
    bool beginImportRoot(SnippetEntry const& entry); // 根标签片段：解析并打开“填写标签名”模态窗
    bool doImportRootNamed();                        // 把待导入的根 Compound 按用户输入名插入目标 Compound
    bool doImportSnippet(SnippetEntry const& entry);
    void scanSnippets();
    void handleShortcuts();

    // 状态提示（工具栏下方红色警告 / 绿色成功）
    void setStatus(bool error, std::string const& msg);
    void warn(std::string const& msg);
    void info(std::string const& msg);

    // 按路径取/建持久的行内编辑缓冲区
    std::vector<char>& bufFor(std::string const& key, std::string const& initial, size_t minSize = 64);
    void eraseBuf(std::string const& key);

    CompoundTag                          mRoot;
    bool                                 mEmbedded      = false; // 嵌入在物品栏弹窗 etc.：不操作全局物品栏编辑器
    bool                                 mLoaded        = false;
    bool                                 mDirty         = false;
    std::string                          mBaselineSnbt;      // 载入/写入后基准（判断是否真的改过）
    char                                 mSearch[128]   = {};
    bool                                 mHex           = false;
    int                                  mExpandRequest = 0; // 1=展开全部 -1=折叠全部
    uint64_t                             mDirtyGen      = 0;
    std::unordered_map<uint64_t, std::vector<char>> mBufs;

    // ---- 撤销 / 重做 ----
    static constexpr size_t kMaxUndo = 50;
    std::vector<Snapshot>   mUndo;
    std::vector<Snapshot>   mRedo;
    bool                    mPendingEditSnapshot = false;
    CompoundTag             mPendingEditRoot;

    // ---- 平滑滚动（NBT 树滚轮缓动）----
    bool  mScrollActive = false;
    float mScrollShown  = 0.0f; // 当前显示滚动位置
    float mScrollTarget = 0.0f; // 目标滚动位置
    float mLastScroll   = 0.0f; // 上一帧结束时的滚动位置
    float mLastScrollMax = 0.0f; // 上一帧树的可滚动最大距离
    bool  mWheelOverNumeric = false; // 上一帧滚轮落在数值框（悬停 / 编辑中）：本帧树不响应滚轮

    // ---- 多选 / 右键 ----
    std::set<std::string>  mSelected;
    std::vector<ClipEntry> mClipboard;
    std::vector<std::string> mClipSourcePaths;  // 最近一次复制/剪切的来源路径（键盘粘贴时判断“是否粘贴到自身”）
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

    // ---- 根标签导出/导入（无名称 Compound：导入时需用户命名）----
    bool        mExportRootMode     = false; // 导出模态窗：导出整个根 Compound
    bool        mRequestImportRootName = false; // 下一帧打开“导入根标签命名”模态窗
    CompoundTag mImportRootTag;              // 待导入的根 Compound 副本
    CompoundTag* mImportRootTarget  = nullptr; // 目标 Compound（mRoot 内；模态窗打开期间有效）
    std::string mImportRootTargetDesc;
    char        mImportRootName[160] = {};
    std::string mImportRootError;
    bool        mImportRootFromSnippet = false; // 导入模态窗是否因根片段而关闭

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
