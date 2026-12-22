#pragma once

#include "world/Selection.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <imgui.h>

namespace bedieditor {

// 2D 俯视地图画布：区块地表色缓存（贴图平均色×群系染色/群系色/高度/方块名/群系 id）+ ImDrawList 渲染
// + 左键拖动平移、右键选取（点选/双击选整区块/框选，PS 风格新建/加选/减选）+ 滚轮缩放
// + 多点选（Ctrl+右键）+ 悬停信息
class MapView {
public:
    static MapView& getInstance();

    void onEnterWorld();
    void onLeaveWorld();
    void onPlayerUpdate(); // 每帧由 PlayerHook 调用

    // 方块变化监听调用（游戏线程）：标记所在区块需立即重扫
    void markChunkDirty(int cx, int cz, int dim);
    // 清空缓存重新扫描（"刷新地图"按钮）
    void requestFullRescan();

    // 选中指定方块（地图会以它为中心、取消跟随）
    void selectBlock(int x, int y, int z);
    // 请求选中准星当前所指的方块（经快照异步生效；命中后地图居中该方块）
    void selectCrosshairBlock();
    // 每帧应用准星快照（EditorWindow 每帧调用，与当前页签无关）
    void applyCrosshairSnapshot();

    // 在 EditorWindow 地图页签内绘制（渲染线程；hovered 由调用方用 InvisibleButton 判定）
    void drawCanvas(ImVec2 rectMin, ImVec2 rectMax, bool hovered);

    void resetView();

    bool  follow() const { return mFollow; }
    void  setFollow(bool f) { mFollow = f; }
    float zoom() const { return mZoom; }

    // 地图显示开关
    bool  showGrid() const { return mShowGrid; }
    void  setShowGrid(bool v) { mShowGrid = v; }
    bool  showCoords() const { return mShowCoords; }
    void  setShowCoords(bool v) { mShowCoords = v; }
    bool  showBiomeColors() const { return mShowBiomeColors; }
    void  setShowBiomeColors(bool v) { mShowBiomeColors = v; }

    struct Picked {
        bool valid = false;
        int  x     = 0;
        int  y     = 0;
        int     z = 0;
    };
    Picked picked() const { return mPicked; }

    // 矩形选区（PS 风格矩形选框工具）：
    //   右键点击 = 选方块；右键双击 = 选整区块；右键拖动 = 框选；
    //   选区模式：新建（替换）/ 加选 / 减选；拖动时按住 Shift = 临时加选、Alt = 临时减选
    enum class SelMode { Replace, Add, Subtract };
    SelMode selMode() const { return mSelMode; }
    void    setSelMode(SelMode m) { mSelMode = m; }

    struct Selection {
        bool valid = false;
        int  x1 = 0, z1 = 0, x2 = 0, z2 = 0; // 加选矩形的外包框
    };
    Selection selection() const { return mSel; }
    std::vector<SelOp> selectionOps() const { return mSelOps; }
    // 有效选中格子数（-1 = 区域过大未精确统计）
    int selectionBlocks() const;
    // 由外部（准星/程序）设置的选区（单点或矩形，替换选区）
    void setSelection(int x1, int z1, int x2, int z2);
    void clearSelection();

    // 多点选择：Ctrl+右键点击地图添加/取消一个方块（y 取该列地表高度），用于批量加 HSA 刷怪点
    struct MultiPick {
        int x = 0, y = 0, z = 0;
    };
    std::vector<MultiPick> multiPoints() const { return mMulti; }
    int                    multiCount() const { return static_cast<int>(mMulti.size()); }
    void                   clearMulti() { mMulti.clear(); }

    // 鼠标悬停方块信息（渲染线程每帧更新）
    struct HoverInfo {
        bool        valid = false;
        int         x = 0, y = 0, z = 0;
        int         biomeId = -1;
        std::string blockName;
    };
    HoverInfo hoverInfo() const { return mHover; }

private:
    MapView() = default;

    static constexpr int      kScanRadius   = 12;   // 扫描半径（区块）
    static constexpr uint64_t kRescanFrames = 1200; // 已加载区块兜底重扫周期（帧，约 20s；方块变化由监听即时标脏）
    static constexpr int      kScanBudget   = 3;    // 每次更新最多扫描区块数

    struct ChunkColors {
        std::array<uint32_t, 256> rgba{};      // 每列地表色（已含高光/阴影）
        std::array<uint32_t, 256> biomeRgba{}; // 每列群系色（草地染色）
        std::array<uint16_t, 256> biomeIds{};  // 每列地表群系 id
        std::array<uint16_t, 256> nameIdx{};   // 每列方块名索引（1 起；0 = 无）
        std::array<int16_t, 256>  heights{};   // 每列地表高度
        uint64_t                  lastScanFrame = 0;
        bool                      present        = false;
    };

    enum class DragMode { None, Replace, Add, Subtract };

    uint64_t chunkKey(int cx, int cz, int dim) const;
    // 扫描一个区块并写入缓存；返回 false 表示贴图尚未加载完（本帧预算用完，需稍后重扫）
    bool   scanChunk(int cx, int cz);
    ImVec2 project(float wx, float wz, ImVec2 center, float zoom) const;
    void   handleWheel();

    // 右键点击类操作
    void pickBlockAt(int wx, int wz);
    void toggleMultiAt(int wx, int wz);
    void selectChunkAt(int wx, int wz);

    // 选区辅助
    std::vector<SelOp> effectiveOps() const; // 已提交操作 + 正在拖拽的预览
    void               recomputeSelection();
    void               commitDrag();

    // 游戏线程（onPlayerUpdate/scanChunk）与渲染线程（drawCanvas）共享缓存
    mutable std::mutex                        mCacheMutex;
    std::unordered_map<uint64_t, ChunkColors> mChunks;
    std::vector<std::string>                  mBlockNames; // 方块名池（扫描时登记）

    std::deque<std::pair<int, int>> mQueue;
    size_t                          mQueuePos     = 0;
    int                             mQueueCenterX = 0;
    int                             mQueueCenterZ = 0;
    int                             mQueueDim     = -1;
    // 方块变化触发的优先重扫队列（protected by mCacheMutex）
    std::deque<std::pair<int, int>> mDirtyQueue;
    // 等贴图加载完再重扫的区块（游戏线程）
    std::deque<std::pair<int, int>> mPendingQueue;
    uint64_t                        mFrame        = 0;
    uint64_t                        mScans        = 0;
    uint64_t                        mLastLogFrame = 0;

    float  mCenterX = 0.0f;
    float  mCenterZ = 0.0f;
    float  mZoom    = 4.0f;
    float  mZoomTarget = 4.0f; // 平滑缩放目标（界面动画开启时 lerp 到它）
    bool   mFollow  = true;
    bool   mFollowSnap = true; // 进世界 / 重置视口后的第一帧直接吸附到玩家
    std::chrono::steady_clock::time_point mLastUpdate{};

    bool     mHovered     = false;
    bool     mPanning     = false; // 左键拖拽平移中
    bool     mPendingCrosshair   = false;
    uint64_t mSeenCrosshairGen   = 0;

    // 显示开关
    bool mShowGrid        = true;
    bool mShowCoords      = true;
    bool mShowBiomeColors = false;

    // 选区状态
    SelMode mSelMode = SelMode::Replace;
    DragMode mDragMode = DragMode::None;
    DragMode mDragOp   = DragMode::Replace;
    int      mDragX0   = 0;
    int      mDragZ0   = 0;
    SelRect  mDragRect{};
    std::vector<SelOp> mSelOps;
    Selection mSel;
    uint64_t  mSelVersion = 0;
    mutable int      mSelBlocksCache        = -1;
    mutable uint64_t mSelBlocksCacheVersion = 0;

    // 右键交互状态（按下位置 / 是否已开始拖动 / 双击等已处理需忽略本次拖动）
    bool   mRightDown     = false;
    bool   mDragPending   = false;
    bool   mRightSuppress = false;
    ImVec2 mRightDownPos{};

    ImVec2 mLastRectMin{};
    ImVec2 mLastRectMax{};

    Picked    mPicked;
    std::vector<MultiPick> mMulti; // Ctrl+右键多点选择（渲染线程读写）
    HoverInfo mHover;
};

} // namespace bedieditor
