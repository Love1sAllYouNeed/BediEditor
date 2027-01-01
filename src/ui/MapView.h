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
// + 左键拖动平移、右键选取（点选/双击选整区块/PS 风格矩形选框：新建/加选/减选，可叠成任意直角多边形区域）
// + Ctrl+右键单击切换多点选 / Ctrl+右键拖动连续多选方块（橙色点，不加选框）；Ctrl+Shift/Alt+右键拖动（未按在选区上）仍可加/减选框
// + Ctrl+Shift 或 Ctrl+Alt + 右键按住选区拖动 = 整体平移选区（不改变形状；悬停/拖动时选区边框加粗发光并有动画）
// + 选区交互自绘鼠标光标：普通十字 / 十字+加号 / 十字+减号 / 指针+虚线小选框（悬停地图画布或地图拖拽捕获期间替换软件光标；
//   大小由设置项 cursorScale 控制，0.5..2.0，默认 1.0，可实时预览）
// + 滚轮缩放 + 悬停信息；设置项「地图左右键互换」开启时平移与选取按键互换（仅地图内）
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
    bool  showLoadRange() const { return mShowLoadRange; }
    void  setShowLoadRange(bool v) { mShowLoadRange = v; }

    struct Picked {
        bool valid = false;
        int  x     = 0;
        int  y     = 0;
        int     z = 0;
    };
    Picked picked() const { return mPicked; }

    // 矩形选区（PS 风格矩形选框工具）：
    //   选择键（默认右键；设置里可左右键互换）点击 = 选方块；双击 = 选整区块；拖动 = 按当前模式框选；
    //   选区模式：新建（替换）/ 加选 / 减选；拖动时按住 Shift = 临时加选、Alt = 临时减选；
    //   Ctrl+选择键单击 = 多点选择（切换）；Ctrl+选择键拖动 = 连续多选方块（沿拖动路径添加橙色点，不加选框）；
    //   Ctrl+Shift/Alt+选择键拖动（未按在选区上）= 加选框 / 减选框；Ctrl+Shift/Alt+选择键按住选区拖动 = 整体平移选区。
    //   未按在选区上时 Ctrl+Shift = 加选框、Ctrl+Alt = 减选框（保持原行为）。
    //   另一键（默认左键）拖动 = 平移地图（互换后为右键）。
    //   选区由若干矩形加/减操作按顺序合成：可形成任意直角多边形/带洞区域，绘制时高亮真实区域并沿轮廓画流动虚线。
    //   鼠标在地图画布上时按当前交互自绘光标（ImDrawList 矢量）：普通十字 = 新建/框选；十字+加号 = 加选；
    //   十字+减号 = 减选；指针+右下角虚线小选框 = Ctrl+Shift/Alt 悬停在选区上或正在移动选区。
    enum class SelMode { Replace, Add, Subtract };
    SelMode selMode() const { return mSelMode; }
    void    setSelMode(SelMode m) { mSelMode = m; }

    // ---- 自绘选区光标大小 / 预览（设置页「地图光标」）----
    // 当前地图选区光标缩放（读取 UiTheme::settings().cursorScale 并钳制到 0.5..2.0；默认 1.0）
    float cursorScale() const;
    // 用与地图画布相同的矢量绘制代码在任意位置 / 缩放 / 类型预览选区光标：
    //   kind: 0=选区（十字） 1=加选（十字+加号） 2=减选（十字+减号） 3=移动（指针+虚线选框）
    //   scale: 光标缩放（设置页传入 cursorScale；拖动中的 1.08× 高亮放大由运行时另外叠加）
    //   glow: true 时叠加主题色光晕（与拖动中的高亮样式一致）
    // 直接画到调用方提供的 ImDrawList 上（如设置页预览框 / 子窗口），不修改任何地图状态。
    static void drawCursorPreview(ImDrawList* dl, ImVec2 center, int kind, float scale, bool glow = false);

    struct Selection {
        bool valid = false;
        int  x1 = 0, z1 = 0, x2 = 0, z2 = 0; // 实际选中区域的紧包围框（不是加选矩形的外包框）
    };
    Selection selection() const { return mSel; }
    std::vector<SelOp> selectionOps() const { return mSelOps; }
    // 有效选中格子数（精确值；仅超出 int 范围时为 -1）
    int selectionBlocks() const;
    // 由外部（准星/程序）设置的选区（单点或矩形，替换选区）
    void setSelection(int x1, int z1, int x2, int z2);
    void clearSelection();

    // 多点选择：Ctrl+右键点击切换一个方块 / Ctrl+右键拖动连续添加经过的方块（y 取该列地表高度），用于批量加 HSA 刷怪点
    struct MultiPick {
        int x = 0, y = 0, z = 0;
    };
    std::vector<MultiPick> multiPoints() const { return mMulti; }
    int                    multiCount() const { return static_cast<int>(mMulti.size()); }
    void                   clearMulti(); // 一键清除全部多选方块（橙色点），清空并写日志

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

    // 选区交互自绘光标（ImDrawList 矢量绘制；仅在悬停地图画布时替换 ImGui 软件光标）
    enum class CursorKind { Select, Add, Subtract, Move };
    struct CursorState {
        CursorKind kind   = CursorKind::Select;
        bool       active = false; // 正在拖动选区 / 移动：光标略微放大并带主题色光晕
        bool       show   = false; // 是否隐藏软件光标并绘制自绘光标
    };
    // 由当前选区交互状态与修饰键推导光标（判定逻辑与 drawCanvas 中的鼠标处理保持一致）
    CursorState resolveCursorState(ImVec2 mouse, ImVec2 center, int mwx, int mwz) const;
    // 在鼠标热点处绘制自绘光标（前景层，覆盖窗口与地图内容）
    void        drawSelectionCursor(CursorState const& state, ImVec2 mouse) const;

    uint64_t chunkKey(int cx, int cz, int dim) const;
    // 扫描一个区块并写入缓存；返回 false 表示贴图尚未加载完（本帧预算用完，需稍后重扫）
    bool   scanChunk(int cx, int cz);
    ImVec2 project(float wx, float wz, ImVec2 center, float zoom) const;
    void   handleWheel();

    // 右键点击类操作
    void pickBlockAt(int wx, int wz);
    void toggleMultiAt(int wx, int wz);
    bool addMultiAt(int wx, int wz); // 仅添加（已存在则跳过），返回是否新增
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
    bool mShowLoadRange   = true; // 可加载/可编辑范围（服务端已加载区块）叠加层；可开关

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
    mutable uint64_t mSelBlocksCacheVersion = ~0ull; // 初始与 mSelVersion(0) 不同，避免未进世界时命中初值 -1

    // 右键交互状态（按下位置 / 是否已开始拖动 / 双击等已处理需忽略本次拖动）
    bool   mRightDown     = false;
    bool   mDragPending   = false;
    bool   mRightSuppress = false;
    bool   mDragCtrl      = false; // 本次选择键按下时按着 Ctrl（单击=多点选；拖动=连续多选；+Shift/Alt=加/减选框）
    bool   mLastWasDrag   = false; // 上一次选择键交互是框选/移动：避免被 ImGui 误判为双击选整区块
    ImVec2 mRightDownPos{};

    // 选区整体平移（Ctrl+Shift / Ctrl+Alt + 选择键按住选区拖动）：不改变形状，所有矩形操作整体平移
    bool               mMoveHover    = false; // 悬停在选区上且按住移动修饰键（边框加粗提示）
    bool               mMoveActive   = false; // 正在拖动选区
    float              mMoveHoverT   = 0.0f;  // 加粗/发光过渡 0→1（动画）
    ImVec2             mMovePressMouse{};
    int                mMoveDx       = 0;
    int                mMoveDz       = 0;
    std::vector<SelOp> mMoveBaseOps;          // 按下时的选区操作（按偏移量平移得到当前选区）

    ImVec2 mLastRectMin{};
    ImVec2 mLastRectMax{};

    Picked    mPicked;
    std::vector<MultiPick> mMulti; // Ctrl+右键多点选择（渲染线程读写）
    // Ctrl+右键拖动连续多选：沿拖动路径（Bresenham）把经过的方块加入 mMulti；不做加选框
    bool mMultiDrag      = false;
    int  mMultiDragLastX = 0;
    int  mMultiDragLastZ = 0;
    int  mMultiDragAdded = 0;
    HoverInfo mHover;
};

} // namespace bedieditor
