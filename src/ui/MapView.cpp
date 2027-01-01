#include "ui/MapView.h"

#include "diag/Log.h"
#include "ui/UiTheme.h"
#include "world/BlockTex.h"
#include "world/ChunkOps.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <mc/world/level/ChunkBlockPos.h>
#include <mc/world/level/ChunkLocalHeight.h>
#include <mc/world/level/biome/biome_color_sampling/BiomeColorSampling.h>
#include <mc/world/level/chunk/SubChunk.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace bedieditor {

namespace {


// 1.26.51 的 BlockType::mMaterial 是 Material 对象；1.26.60 是 TypedStorage 包装（支持 ->）。模板里 if constexpr 才能只编译一支。
template <class BlockTypeT>
auto blockMaterialType(BlockTypeT const& bt) {
    if constexpr (requires { bt.mMaterial->mType; }) return bt.mMaterial->mType;
    else return bt.mMaterial.mType;
}

// 游戏地图色（0xAARRGGBB）→ ImGui ImU32（R 在最低字节）
uint32_t argbToImGui(int argb) {
    uint32_t r = static_cast<uint32_t>((argb >> 16) & 0xFF);
    uint32_t g = static_cast<uint32_t>((argb >> 8) & 0xFF);
    uint32_t b = static_cast<uint32_t>(argb & 0xFF);
    return r | (g << 8) | (b << 16) | (255u << 24);
}

// 按亮度系数缩放 ImGui 颜色（保持 alpha）
uint32_t shadeColor(uint32_t c, float shade) {
    auto ch = [&](uint32_t v) -> uint32_t {
        return static_cast<uint32_t>(std::clamp(static_cast<int>(std::lround(v * shade)), 0, 255));
    };
    return ch(c & 0xFFu) | (ch((c >> 8) & 0xFFu) << 8) | (ch((c >> 16) & 0xFFu) << 16) | (c & 0xFF000000u);
}

// PS 风格黑白动态选框（任意直角边界线段）：黑色粗底框 + 流动的白色虚线段。
// 虚线相位锚定在屏幕坐标上，所以拐角与相邻合并边段之间图案连续，整圈像一条流动的蚂蚁线。
// bold（0..1）= 选区可移动/正在移动时的加粗与发光程度（悬停时平滑加粗，拖动时带呼吸脉冲）；active = 正在拖动。
void drawMarchingSegment(ImDrawList* dl, ImVec2 a, ImVec2 b, float time, float bold, bool active) {
    float const dx  = b.x - a.x;
    float const dy  = b.y - a.y;
    if (std::fabs(dx) < 0.5f && std::fabs(dy) < 0.5f) return;
    bool const  anim  = UiTheme::getInstance().animMarch();
    float const pulse = (active && anim) ? (0.5f + 0.5f * std::sin(time * 7.0f)) : 0.0f;
    float const bl    = std::clamp(bold, 0.0f, 1.0f);
    if (bl > 0.01f) {
        // 主题色外发光（蓝）：越接近可拖动状态越明显，拖动时轻微呼吸
        int const glowA = static_cast<int>(std::clamp(70.0f + 85.0f * bl + 35.0f * pulse, 0.0f, 230.0f));
        dl->AddLine(a, b, IM_COL32(96, 176, 255, glowA), 9.0f + 4.0f * bl + 2.0f * pulse);
    }
    dl->AddLine(a, b, IM_COL32(0, 0, 0, 235), 4.0f + 2.6f * bl + (active ? 0.8f + 1.0f * pulse : 0.0f));
    float const dash   = 7.0f;
    float const gap    = 6.0f;
    float const period = dash + gap;
    // 界面动画关闭时选框虚线静止（offset 固定为 0）
    float const offset = anim ? std::fmod(time * 34.0f, period) : 0.0f;
    bool const  horiz  = std::fabs(dx) >= std::fabs(dy);
    float const lo     = horiz ? std::min(a.x, b.x) : std::min(a.y, b.y);
    float const hi     = horiz ? std::max(a.x, b.x) : std::max(a.y, b.y);
    float const fixed  = horiz ? a.y : a.x;
    float const wWhite = 2.0f + 1.9f * bl + (active ? 0.5f * pulse : 0.0f);
    for (float s = offset + std::floor((lo - offset) / period) * period; s < hi; s += period) {
        float const s0 = std::max(s, lo);
        float const s1 = std::min(s + dash, hi);
        if (s1 <= s0) continue;
        if (horiz) dl->AddLine(ImVec2(s0, fixed), ImVec2(s1, fixed), IM_COL32(255, 255, 255, 255), wWhite);
        else dl->AddLine(ImVec2(fixed, s0), ImVec2(fixed, s1), IM_COL32(255, 255, 255, 255), wWhite);
    }
}

// 选区平移：把一组矩形操作整体平移 (dx, dz) 格
std::vector<SelOp> translatedOps(std::vector<SelOp> const& ops, int dx, int dz) {
    std::vector<SelOp> out = ops;
    for (auto& op : out) {
        op.r.x1 += dx;
        op.r.x2 += dx;
        op.r.z1 += dz;
        op.r.z2 += dz;
    }
    return out;
}

// 鼠标是否落在选区上（Ctrl+Shift/Alt 拖动移动选区用）：区域内部任意格子，或轮廓线 8px 以内
bool mouseOverSelection(
    SelRegion const& region,
    ImVec2           mouse,
    ImVec2           center,
    float            zoom,
    float            centerX,
    float            centerZ,
    int              wx,
    int              wz
) {
    if (!region.valid) return false;
    for (auto const& f : region.fills) {
        if (wx >= f.x1 && wx <= f.x2 && wz >= f.z1 && wz <= f.z2) return true;
    }
    for (auto const& e : region.edges) {
        ImVec2 const p0(center.x + (static_cast<float>(e.x1) - centerX) * zoom, center.y + (static_cast<float>(e.z1) - centerZ) * zoom);
        ImVec2 const p1(center.x + (static_cast<float>(e.x2) - centerX) * zoom, center.y + (static_cast<float>(e.z2) - centerZ) * zoom);
        if (e.z1 == e.z2) {
            float const lo = std::min(p0.x, p1.x) - 8.0f;
            float const hi = std::max(p0.x, p1.x) + 8.0f;
            if (std::fabs(mouse.y - p0.y) <= 8.0f && mouse.x >= lo && mouse.x <= hi) return true;
        } else {
            float const lo = std::min(p0.y, p1.y) - 8.0f;
            float const hi = std::max(p0.y, p1.y) + 8.0f;
            if (std::fabs(mouse.x - p0.x) <= 8.0f && mouse.y >= lo && mouse.y <= hi) return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// 选区交互自绘鼠标光标（对应参考图 1–4 的矢量造型）
//   普通框选：十字（4 条短臂 + 中心点）；加选：十字 + 右下角加号；减选：十字 + 右下角减号；
//   移动选区：经典箭头指针 + 右下角虚线小选框。
// 以鼠标热点为局部原点，单位 = ImGui 像素（已随 DPI/界面缩放）；黑色墨线 + 白色描边（halo）保证在
// 深/浅色地图上都清晰；拖动中整体略微放大并叠加主题色光晕。轴对齐笔画用整像素矩形绘制，保持锐利。
// 整体大小由设置 cursorScale（0.5..2.0）控制，与拖动中的 1.08× 相乘；热点始终锚定在鼠标处。
// drawCursorPreview() 用同一套绘制代码在任意位置 / 缩放 / 类型下绘制（设置页「地图光标」实时预览）。
// ---------------------------------------------------------------------------
constexpr ImU32 kCursorInk      = IM_COL32(18, 20, 26, 255);
constexpr ImU32 kCursorHalo     = IM_COL32(255, 255, 255, 244);
constexpr ImU32 kCursorFill     = IM_COL32(255, 255, 255, 242);
constexpr ImU32 kCursorBoxFill  = IM_COL32(243, 245, 249, 205);
constexpr float kCursorBarHalo  = 1.0f; // 轴对齐笔画每侧白边（整像素）
constexpr float kCursorGlowGrow = 2.6f; // 拖动中光晕每侧外扩

struct CursorPaint {
    ImDrawList* dl     = nullptr;
    ImVec2      origin = ImVec2(0.0f, 0.0f); // 鼠标热点（已对齐整像素）
    float       scale  = 1.0f;              // 拖动中 1.08，其余 1.0
    bool        glowOn = false;
    ImU32       glow   = 0;

    // 箭头斜线 / 多边形用（保留参考图比例，不强制整像素）
    ImVec2 at(float x, float y) const { return ImVec2(origin.x + x * scale, origin.y + y * scale); }
    // 轴对齐矩形用（整像素对齐，避免 2px 笔画发虚）
    ImVec2 px(float x, float y) const {
        return ImVec2(origin.x + std::round(x * scale), origin.y + std::round(y * scale));
    }
};

// 屏幕坐标下的轴对齐实心条
struct CursorBar {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
};

// 轴对齐笔画：先主题色光晕、再白色描边、最后墨线（分三遍画，避免笔画交叠处互相盖住）
void paintCursorBars(CursorPaint const& p, CursorBar const* bars, int count) {
    if (p.glowOn && p.glow != 0) {
        for (int i = 0; i < count; ++i) {
            CursorBar const& b = bars[i];
            p.dl->AddRectFilled(
                ImVec2(b.x0 - kCursorGlowGrow, b.y0 - kCursorGlowGrow),
                ImVec2(b.x1 + kCursorGlowGrow, b.y1 + kCursorGlowGrow),
                p.glow
            );
        }
    }
    for (int i = 0; i < count; ++i) {
        CursorBar const& b = bars[i];
        p.dl->AddRectFilled(
            ImVec2(b.x0 - kCursorBarHalo, b.y0 - kCursorBarHalo),
            ImVec2(b.x1 + kCursorBarHalo, b.y1 + kCursorBarHalo),
            kCursorHalo
        );
    }
    for (int i = 0; i < count; ++i) {
        CursorBar const& b = bars[i];
        p.dl->AddRectFilled(ImVec2(b.x0, b.y0), ImVec2(b.x1, b.y1), kCursorInk);
    }
}

// 横 / 纵笔画：线宽恒为 2px（拖动缩放只作用于位置与长度，线宽不忽粗忽细）
CursorBar cursorHBar(CursorPaint const& p, float x0, float x1, float yCenter) {
    float const y = p.origin.y + std::round(yCenter * p.scale);
    return CursorBar{
        p.origin.x + std::round(x0 * p.scale), y - 1.0f, p.origin.x + std::round(x1 * p.scale), y + 1.0f
    };
}

CursorBar cursorVBar(CursorPaint const& p, float xCenter, float y0, float y1) {
    float const x = p.origin.x + std::round(xCenter * p.scale);
    return CursorBar{
        x - 1.0f, p.origin.y + std::round(y0 * p.scale), x + 1.0f, p.origin.y + std::round(y1 * p.scale)
    };
}

// 十字（图 1）+ 可选右下角加号 / 减号（图 2 / 图 3）：
//   中心 2×2 点；四条 10px 短臂，内端距中心 6px；加号 / 减号中心 (+17, +18)、尺寸 12px（与参考图比例一致）
void drawCrosshairCursor(CursorPaint const& p, int badge) {
    CursorBar bars[8];
    int       n = 0;
    bars[n++]   = CursorBar{p.origin.x - 1.0f, p.origin.y - 1.0f, p.origin.x + 1.0f, p.origin.y + 1.0f}; // 中心点
    bars[n++]   = cursorVBar(p, 0.0f, -16.0f, -6.0f); // 上臂
    bars[n++]   = cursorVBar(p, 0.0f, 6.0f, 16.0f);   // 下臂
    bars[n++]   = cursorHBar(p, -16.0f, -6.0f, 0.0f); // 左臂
    bars[n++]   = cursorHBar(p, 6.0f, 16.0f, 0.0f);   // 右臂
    if (badge > 0) {
        // 右下角加号：横竖各 12px、线宽 2px
        bars[n++] = cursorHBar(p, 11.0f, 23.0f, 18.0f);
        bars[n++] = cursorVBar(p, 17.0f, 12.0f, 24.0f);
    } else if (badge < 0) {
        // 右下角减号：12×2 横杠
        bars[n++] = cursorHBar(p, 11.0f, 23.0f, 18.0f);
    }
    paintCursorBars(p, bars, n);
}

// 移动选区（图 4）：左上角经典箭头指针（尖端 = 鼠标热点）+ 右下角 13×10 虚线小选框
void drawMoveCursor(CursorPaint const& p) {
    // 指针轮廓（局部坐标；总高 18px，右翼 (9,12.5)、内凹 (4,12.5)、尾端 (0,18)，对应参考图比例）
    ImVec2 const pts[4] = {
        p.at(0.0f, 0.0f),
        p.at(9.0f, 12.5f),
        p.at(4.0f, 12.5f),
        p.at(0.0f, 18.0f),
    };
    if (p.glowOn && p.glow != 0) {
        p.dl->AddPolyline(pts, 4, p.glow, ImDrawFlags_Closed, 8.0f); // 拖动中主题色光晕
    }
    // 白色描边 + 白色填充 + 黑色轮廓：经典指针黑边白底，在深 / 浅色地图上都清晰
    p.dl->AddPolyline(pts, 4, kCursorHalo, ImDrawFlags_Closed, 4.2f);
    p.dl->AddConcavePolyFilled(pts, 4, kCursorFill);
    p.dl->AddPolyline(pts, 4, kCursorInk, ImDrawFlags_Closed, 2.0f);

    // 右下角虚线小选框：13×10（局部 x 12..25、y 18..28），顶边与指针尾部平齐
    ImVec2 const r0 = p.px(12.0f, 18.0f);
    ImVec2 const r1 = p.px(25.0f, 28.0f);
    if (p.glowOn && p.glow != 0) {
        p.dl->AddRectFilled(
            ImVec2(r0.x - kCursorGlowGrow, r0.y - kCursorGlowGrow),
            ImVec2(r1.x + kCursorGlowGrow, r1.y + kCursorGlowGrow),
            p.glow
        );
    }
    p.dl->AddRectFilled(r0, r1, kCursorBoxFill); // 浅色半透明填充，保留底图

    // 四边虚线：按边长均分，每边首尾两段落在角上（端点对称）；白描边与墨线分两遍绘制
    constexpr float kDash = 3.0f;
    constexpr float kGap  = 1.5f;
    CursorBar       bars[24];
    int             n = 0;
    auto            addEdge = [&](ImVec2 a, ImVec2 b, bool horizontal) {
        float const L = horizontal ? (b.x - a.x) : (b.y - a.y);
        if (L < 1.0f) return;
        int const   segs = std::max(1, static_cast<int>(std::lround((L + kGap) / (kDash + kGap))));
        float const dash = (L - kGap * static_cast<float>(segs - 1)) / static_cast<float>(segs);
        if (dash < 0.8f) {
            if (n < 24) {
                bars[n++] = horizontal ? CursorBar{a.x, a.y - 1.0f, b.x, a.y + 1.0f}
                                       : CursorBar{a.x - 1.0f, a.y, a.x + 1.0f, b.y};
            }
            return;
        }
        for (int i = 0; i < segs && n < 24; ++i) {
            float const s0 = static_cast<float>(i) * (dash + kGap);
            float const s1 = s0 + dash;
            bars[n++] = horizontal ? CursorBar{a.x + s0, a.y - 1.0f, a.x + s1, a.y + 1.0f}
                                   : CursorBar{a.x - 1.0f, a.y + s0, a.x + 1.0f, a.y + s1};
        }
    };
    addEdge(r0, ImVec2(r1.x, r0.y), true);  // 上边
    addEdge(r0, ImVec2(r0.x, r1.y), false); // 左边
    addEdge(ImVec2(r0.x, r1.y), r1, true);  // 下边
    addEdge(ImVec2(r1.x, r0.y), r1, false); // 右边

    CursorPaint box = p;
    box.glowOn      = false; // 选框光晕已在上方按整体矩形画过，虚线本身不再叠加
    box.glow        = 0;
    paintCursorBars(box, bars, n);
}

} // namespace

MapView& MapView::getInstance() {
    static MapView instance;
    return instance;
}

void MapView::onEnterWorld() {
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        mChunks.clear();
        mDirtyQueue.clear();
    }
    tex::clearCache();
    mQueue.clear();
    mQueuePos     = 0;
    mQueueCenterX = 0;
    mQueueCenterZ = 0;
    mQueueDim     = -1;
    mPendingQueue.clear();
    mPicked       = Picked{};
    mMulti.clear();
    mSelOps.clear();
    mSel          = Selection{};
    mDragMode     = DragMode::None;
    mDragPending  = false;
    mRightDown    = false;
    mRightSuppress = false;
    mDragCtrl     = false;
    mMultiDrag    = false;
    mMultiDragAdded = 0;
    mLastWasDrag  = false;
    mMoveHover    = false;
    mMoveActive   = false;
    mMoveHoverT   = 0.0f;
    mMoveDx       = 0;
    mMoveDz       = 0;
    mMoveBaseOps.clear();
    mSelVersion++;
    mHover        = HoverInfo{};
    mScans        = 0;
    mZoomTarget   = mZoom;
    mFollowSnap   = true;
    mLastUpdate   = {};
    diag::log("MapView: onEnterWorld");
}

void MapView::onLeaveWorld() {
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        mChunks.clear();
        mDirtyQueue.clear();
    }
    tex::clearCache();
    mQueue.clear();
    mPendingQueue.clear();
    mPicked = Picked{};
    mMulti.clear();
    mSelOps.clear();
    mSel      = Selection{};
    mDragMode = DragMode::None;
    mDragPending = false;
    mRightDown   = false;
    mRightSuppress = false;
    mDragCtrl    = false;
    mMultiDrag   = false;
    mMultiDragAdded = 0;
    mLastWasDrag = false;
    mMoveHover   = false;
    mMoveActive  = false;
    mMoveHoverT  = 0.0f;
    mMoveDx      = 0;
    mMoveDz      = 0;
    mMoveBaseOps.clear();
    mSelVersion++;
    mHover = HoverInfo{};
    mZoomTarget = mZoom;
    mFollowSnap = true;
    mLastUpdate = {};
    diag::log("MapView: onLeaveWorld");
}

uint64_t MapView::chunkKey(int cx, int cz, int dim) const {
    // 注意：dim 放最高 8 位、cx/cz 各用 24 位有符号（±838 万区块，足够）。
    // 旧实现把 dim 直接 OR 进 cx 的高字节：正坐标下界区块（cx>0）的 key 高 32 位被 dim 污染，
    // 周期清理时解出的 cx 变成 1677 万 → 下界正坐标区块每 600 帧被全部清空（地图缓存=0、反复重扫）。
    return (uint64_t(uint32_t(dim) & 0xFFu) << 56)
         | (uint64_t(uint32_t(cx) & 0xFFFFFFu) << 32)
         | uint64_t(uint32_t(cz) & 0xFFFFFFu);
}

void MapView::markChunkDirty(int cx, int cz, int dim) {
    auto& w = world();
    if (dim != w.dimId) return;
    std::lock_guard<std::mutex> lock(mCacheMutex);
    auto it = mChunks.find(chunkKey(cx, cz, dim));
    if (it != mChunks.end()) {
        it->second.lastScanFrame = 0; // 兜底：环形队列也会重扫
        if (mDirtyQueue.size() < 512) {
            mDirtyQueue.emplace_back(cx, cz);
        }
    }
}

void MapView::requestFullRescan() {
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        mChunks.clear();
        mDirtyQueue.clear();
    }
    mQueue.clear();
    mQueuePos = 0;
    mQueueDim = -2; // 强制下帧重建队列
    diag::log("MapView: full rescan requested");
}

bool MapView::scanChunk(int cx, int cz) {
    auto& w = world();

    ChunkColors fresh;
    fresh.lastScanFrame = mFrame;

    if (!w.inWorld) {
        fresh.present = false;
        std::lock_guard<std::mutex> lock(mCacheMutex);
        mChunks[chunkKey(cx, cz, w.dimId)] = fresh;
        return true;
    }

    // 区块源每帧现取，绝不跨帧持有
    BlockSource* region = currentRegion();
    if (!region) {
        fresh.present = false;
        std::lock_guard<std::mutex> lock(mCacheMutex);
        mChunks[chunkKey(cx, cz, w.dimId)] = fresh;
        return true;
    }

    LevelChunk* chunk = getLoadedChunk(*region, cx, cz);
    fresh.present = chunk != nullptr;

    std::vector<std::string>                  localNames;
    std::unordered_map<std::string, uint16_t> localMap;
    auto internLocal = [&](std::string const& name) -> uint16_t {
        auto it = localMap.find(name);
        if (it != localMap.end()) return it->second;
        uint16_t idx = static_cast<uint16_t>(localNames.size());
        localNames.push_back(name);
        localMap.emplace(name, idx);
        return idx;
    };

    if (chunk) {
        const int   minY     = region->mMinHeight;
        const auto& subs     = chunk->mSubChunks.get();
        const int   subCount = static_cast<int>(subs.size());
        using SharedTypes::v1_26_20::MaterialType;

        // 下界（dim=1）：高度图常指向屋顶/越界的 128（或 126），照高度图扫会只显示最顶层基岩；
        // 固定从屋顶下方（y=111）扫仍可能扫到天花板（如 (34,20) 的 y=111 下界岩）。
        // 改为「以玩家当前高度为准」：从玩家脚下方块所在 Y 向下找第一个可见方块，玩家上下移动即切换显示层；
        // 地图显示玩家所在层的平台/地形/岩浆海，Ctrl+右键多选与 HSA 的 Y 也都落在玩家所在层。
        bool const nether = (w.dimId == 1);

        // 首个扫描区块的地表采样诊断（只记一次）
        static bool                          sFirstLogged = false;
        int                                  dbgMinH = 9999, dbgMaxH = -9999;
        std::unordered_map<std::string, int> dbgCounts;
        bool                                 pending = false;

        for (int z = 0; z < 16 && !pending; ++z) {
            for (int x = 0; x < 16; ++x) {
                int const idx   = z * 16 + x;
                // 两个高度图取较高者：mHeightmap（常规，通常=地表上方第一格）与 mRenderHeightmap（渲染用，含树叶/水等）
                int const hRaw  = std::max<int>(
                    chunk->mHeightmap.get()[idx].mVal,
                    chunk->mRenderHeightmap.get()[idx].mVal
                ) + minY;
                // 下界以玩家当前高度为准（玩家脚下方块所在 Y）；主世界沿用高度图
                int const playerY = static_cast<int>(std::floor(w.playerY));
                int const startY  = nether
                    ? std::clamp(playerY, minY, region->mMaxHeight - 1)
                    : hRaw;

                if (!nether) {
                    // 地表相关子区块都未加载（占位符）则本列无数据
                    int  r1 = (hRaw - minY) >> 4;
                    int  r2 = (hRaw - 1 - minY) >> 4;
                    bool p1 = (r1 < 0 || r1 >= subCount || subs[r1].isPlaceHolderSubChunk());
                    bool p2 = (r2 < 0 || r2 >= subCount || subs[r2].isPlaceHolderSubChunk());
                    if (p1 && p2) {
                        fresh.rgba[idx] = 0;
                        continue;
                    }
                }
                // 从起始高度往下找第一个可见方块：植物 / 树叶 / 水 / 雪层都算；
                // 玻璃 / 结构空位 / 屏障 / 传送门 是透视方块，继续往下看（与 BedrockMap 一致）。
                // 下界从屋顶下方开始扫描；若仍碰到基岩（屋顶下凸/兜底）先记下、继续找非基岩方块，整列只有基岩才用它。
                std::string   tn;
                std::string   fbName;
                ChunkBlockPos local{static_cast<uchar>(x), ChunkLocalHeight{0}, static_cast<uchar>(z)};
                ChunkBlockPos fbLocal = local;
                int           surfY   = startY;
                int           fbY     = startY;
                bool          found   = false;
                bool          haveFb  = false;
                int const     stepCap = nether ? (region->mMaxHeight - minY) : 12;
                int           y       = startY;
                for (int step = 0; step < stepCap && y >= minY; ++step) {
                    if (nether) {
                        int const r = (y - minY) >> 4;
                        if (r < 0 || r >= subCount || subs[r].isPlaceHolderSubChunk()) {
                            // 整段子区块为占位/空气：跳过该子区块（y = 上一子区块顶部）
                            int const rr = (r < 0) ? 0 : (r >= subCount ? subCount : r);
                            y            = minY + rr * 16 - 1;
                            continue;
                        }
                    }
                    ChunkBlockPos const loc(
                        static_cast<uchar>(x),
                        ChunkLocalHeight{static_cast<short>(y - chunk->mMin->y)},
                        static_cast<uchar>(z)
                    );
                    Block const& b  = chunk->getBlock(loc);
                    std::string  nm = b.getTypeName();
                    if (nm == "minecraft:air" || nm == "minecraft:client_request_placeholder_block") {
                        --y;
                        continue;
                    }
                    // 1.26.51 的 BlockType::mMaterial 是 Material 对象；1.26.60 是 TypedStorage 包装（支持 ->）
                    auto const& bt = b.getBlockType();
                    auto        mt = blockMaterialType(bt);
                    if (mt == MaterialType::Glass || mt == MaterialType::StructureVoid
                        || mt == MaterialType::Barrier || mt == MaterialType::Portal) {
                        --y;
                        continue;
                    }
                    if (nether && nm == "minecraft:bedrock") {
                        if (!haveFb) {
                            haveFb  = true;
                            fbName  = nm;
                            fbLocal = loc;
                            fbY     = y;
                        }
                        --y;
                        continue;
                    }
                    tn    = std::move(nm);
                    local = loc;
                    surfY = y;
                    found = true;
                    break;
                }
                if (!found && haveFb) {
                    found = true;
                    tn    = std::move(fbName);
                    local = fbLocal;
                    surfY = fbY;
                }
                if (!found) {
                    fresh.rgba[idx] = 0;
                    continue;
                }
                if (!sFirstLogged) {
                    dbgMinH = std::min(dbgMinH, startY);
                    dbgMaxH = std::max(dbgMaxH, startY);
                    ++dbgCounts[tn];
                }
                fresh.heights[idx] = static_cast<int16_t>(surfY);
                Block const& block = chunk->getBlock(local);
                uint32_t     color = 0;
                uint32_t     biomeColor = IM_COL32(40, 44, 56, 255);
                uint16_t     biomeId = 0;
                uint16_t     nameIdx = 0;
                {
                    BlockPos     wpos(cx * 16 + x, surfY, cz * 16 + z);
                    Biome const& biome = chunk->getBiome(local);
                    biomeId            = static_cast<uint16_t>(biome.mId.get().mValue);
                    biomeColor         = argbToImGui(BiomeColorSampling::getMapGrassColor(biome, wpos));
                    biomeColor |= 0xFF000000u;
                    if (tn == "minecraft:water") {
                        color = argbToImGui(BiomeColorSampling::getWaterColor(biome, wpos));
                    } else {
                        bool pend = false;
                        color     = packColor(mapColorOf(block, *region, wpos, pend)) | 0xFF000000u;
                        if (pend) {
                            pending = true;
                            break;
                        }
                    }
                    nameIdx = static_cast<uint16_t>(internLocal(tn) + 1);
                }
                fresh.rgba[idx]      = color;
                fresh.biomeRgba[idx] = biomeColor;
                fresh.biomeIds[idx]  = biomeId;
                fresh.nameIdx[idx]   = nameIdx;
            }
        }
        if (pending) return false; // 贴图加载预算用完：不写缓存，稍后重扫该区块

        // 高度阴影（光从西北来）：迎光坡亮、背光坡暗，让 2D 地图有立体感
        for (int z = 0; z < 16; ++z) {
            for (int x = 0; x < 16; ++x) {
                int const idx = z * 16 + x;
                if (fresh.rgba[idx] == 0) continue;
                int const h  = fresh.heights[idx];
                int const hW = (x > 0) ? fresh.heights[idx - 1] : h;
                int const hN = (z > 0) ? fresh.heights[idx - 16] : h;
                float     s  = 1.0f + static_cast<float>((h - hW) + (h - hN)) * 0.045f;
                s            = std::clamp(s, 0.60f, 1.38f);
                fresh.rgba[idx] = shadeColor(fresh.rgba[idx], s);
                fresh.biomeRgba[idx] = shadeColor(fresh.biomeRgba[idx], 1.0f + (s - 1.0f) * 0.5f);
            }
        }

        if (!sFirstLogged && !dbgCounts.empty()) {
            sFirstLogged = true;
            std::vector<std::pair<int, std::string>> top;
            top.reserve(dbgCounts.size());
            for (auto const& kv : dbgCounts) top.emplace_back(-kv.second, kv.first);
            std::sort(top.begin(), top.end());
            std::string s;
            for (size_t i = 0; i < top.size() && i < 8; ++i) {
                s += " " + top[i].second + "x" + std::to_string(-top[i].first);
            }
            diag::log(
                "MapView: first chunk (%d,%d) scan: hRaw=%d..%d, top blocks:%s",
                cx,
                cz,
                dbgMinH,
                dbgMaxH,
                s.c_str()
            );
        }
    }

    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        // 合并本区块用到的方块名到全局名池
        if (!localNames.empty()) {
            std::vector<uint16_t> localToGlobal(localNames.size(), 0);
            for (size_t i = 0; i < localNames.size(); ++i) {
                uint16_t g = 0;
                for (size_t k = 0; k < mBlockNames.size(); ++k) {
                    if (mBlockNames[k] == localNames[i]) {
                        g = static_cast<uint16_t>(k + 1);
                        break;
                    }
                }
                if (g == 0) {
                    mBlockNames.push_back(localNames[i]);
                    g = static_cast<uint16_t>(mBlockNames.size());
                }
                localToGlobal[i] = g;
            }
            for (int i = 0; i < 256; ++i) {
                uint16_t li = fresh.nameIdx[i];
                if (li > 0 && li <= localToGlobal.size()) fresh.nameIdx[i] = localToGlobal[li - 1];
            }
        }
        mChunks[chunkKey(cx, cz, w.dimId)] = fresh;
    }
    ++mScans;
    return true;
}

void MapView::onPlayerUpdate() {
    ++mFrame;
    auto& w = world();
    if (!w.inWorld) return;
    tex::frameReset(); // 每帧重置贴图加载预算

    if (mFollow) {
        // 界面动画开启时平滑跟随玩家；关闭时直接吸附
        bool const smooth = UiTheme::getInstance().animMap() && !mFollowSnap;
        if (!smooth) {
            mCenterX    = w.playerX;
            mCenterZ    = w.playerZ;
            mFollowSnap = false;
        } else {
            float dt = 1.0f / 60.0f;
            auto  now = std::chrono::steady_clock::now();
            if (mLastUpdate.time_since_epoch().count() != 0) {
                dt = std::chrono::duration<float>(now - mLastUpdate).count();
                dt = std::clamp(dt, 0.0f, 0.10f);
            }
            float const k  = 1.0f - std::exp(-dt * 12.0f);
            float const dx = w.playerX - mCenterX;
            float const dz = w.playerZ - mCenterZ;
            if (std::fabs(dx) + std::fabs(dz) < 0.02f) {
                mCenterX = w.playerX;
                mCenterZ = w.playerZ;
            } else {
                mCenterX += dx * k;
                mCenterZ += dz * k;
            }
        }
        mLastUpdate = std::chrono::steady_clock::now();
    }

    const int pcx = static_cast<int>(std::floor(w.playerX / 16.0));
    const int pcz = static_cast<int>(std::floor(w.playerZ / 16.0));

    if (mQueueCenterX != pcx || mQueueCenterZ != pcz || mQueueDim != w.dimId) {
        mQueueCenterX = pcx;
        mQueueCenterZ = pcz;
        mQueueDim     = w.dimId;
        mQueue.clear();
        for (int r = 0; r <= kScanRadius; ++r) {
            for (int dx = -r; dx <= r; ++dx) {
                for (int dz = -r; dz <= r; ++dz) {
                    if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                    mQueue.emplace_back(dx, dz);
                }
            }
        }
        mQueuePos = 0;
    }

    int budget = kScanBudget;
    int passes = 0;

    // 0) 先补扫等贴图加载的区块（贴图加载预算每帧重置，逐帧补齐）
    while (budget > 0 && !mPendingQueue.empty()) {
        auto [cx, cz] = mPendingQueue.front();
        mPendingQueue.pop_front();
        if (!scanChunk(cx, cz)) mPendingQueue.emplace_back(cx, cz);
        --budget;
    }

    // 1) 优先处理方块变化标脏的区块（即时刷新）
    while (budget > 0) {
        std::pair<int, int> dirty;
        {
            std::lock_guard<std::mutex> lock(mCacheMutex);
            if (mDirtyQueue.empty()) break;
            dirty = mDirtyQueue.front();
            mDirtyQueue.pop_front();
        }
        if (!scanChunk(dirty.first, dirty.second)) mPendingQueue.emplace_back(dirty.first, dirty.second);
        --budget;
    }

    // 2) 环形队列：首次扫描 + 定期兜底重扫
    const size_t n = mQueue.size();
    while (budget > 0 && passes < static_cast<int>(n) && !mQueue.empty()) {
        ++passes;
        auto [dx, dz] = mQueue[mQueuePos % n];
        mQueuePos     = (mQueuePos + 1) % n;
        const int cx  = mQueueCenterX + dx;
        const int cz  = mQueueCenterZ + dz;

        bool needScan = false;
        {
            std::lock_guard<std::mutex> lock(mCacheMutex);
            auto it   = mChunks.find(chunkKey(cx, cz, w.dimId));
            needScan = (it == mChunks.end()) || !it->second.present
                    || it->second.lastScanFrame + kRescanFrames < mFrame;
        }
        if (needScan) {
            if (!scanChunk(cx, cz)) mPendingQueue.emplace_back(cx, cz);
            --budget;
        }
    }

    // 定期清理离开范围的缓存
    if (mFrame % 600 == 0) {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        for (auto it = mChunks.begin(); it != mChunks.end();) {
            int cx = static_cast<int>((it->first >> 32) & 0xFFFFFFu);
            int cz = static_cast<int>(it->first & 0xFFFFFFu);
            if (cx & 0x800000) cx |= ~0xFFFFFF;
            if (cz & 0x800000) cz |= ~0xFFFFFF;
            if (std::abs(cx - pcx) > kScanRadius + 4 || std::abs(cz - pcz) > kScanRadius + 4) {
                it = mChunks.erase(it);
            } else {
                ++it;
            }
        }
    }

    // 诊断：每约 10 秒记一次地图刷新统计
    if (mFrame - mLastLogFrame >= 600) {
        mLastLogFrame = mFrame;
        size_t cached = 0, present = 0;
        {
            std::lock_guard<std::mutex> lock(mCacheMutex);
            cached = mChunks.size();
            for (auto const& kv : mChunks) {
                if (kv.second.present) ++present;
            }
        }
        diag::log(
            "MapView: frame=%llu scansTotal=%llu cached=%zu present=%zu center=(%d,%d)",
            (unsigned long long)mFrame,
            (unsigned long long)mScans,
            cached,
            present,
            pcx,
            pcz
        );
    }
}

ImVec2 MapView::project(float wx, float wz, ImVec2 center, float zoom) const {
    return ImVec2(center.x + (wx - mCenterX) * zoom, center.y + (wz - mCenterZ) * zoom);
}

void MapView::handleWheel() {
    ImGuiIO& io = ImGui::GetIO();
    if (!mHovered || io.MouseWheel == 0.0f) return;

    ImVec2 center((mLastRectMin.x + mLastRectMax.x) * 0.5f, (mLastRectMin.y + mLastRectMax.y) * 0.5f);
    ImVec2 m = io.MousePos;

    float const factor = (io.MouseWheel > 0 ? 1.2f : 1.0f / 1.2f);
    if (UiTheme::getInstance().animMap()) {
        // 平滑缩放：只改目标值，由 drawCanvas 逐帧以鼠标为锚点插值
        mZoomTarget = std::clamp(mZoomTarget * factor, 1.0f, 64.0f);
    } else {
        float worldX = mCenterX + (m.x - center.x) / mZoom;
        float worldZ = mCenterZ + (m.y - center.y) / mZoom;
        mZoom        = std::clamp(mZoom * factor, 1.0f, 64.0f);
        mZoomTarget  = mZoom;
        mCenterX     = worldX - (m.x - center.x) / mZoom;
        mCenterZ     = worldZ - (m.y - center.y) / mZoom;
    }
    mFollow = false;
}

void MapView::pickBlockAt(int wx, int wz) {
    int  cx = wx >> 4, cz = wz >> 4;
    int  h    = 0;
    bool have = false;
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        auto it = mChunks.find(chunkKey(cx, cz, world().dimId));
        if (it != mChunks.end() && it->second.present) {
            h    = it->second.heights[(wz & 15) * 16 + (wx & 15)];
            have = true;
        }
    }
    if (have) mPicked = Picked{true, wx, h, wz};
}

void MapView::toggleMultiAt(int wx, int wz) {
    int  cx = wx >> 4, cz = wz >> 4;
    int  h    = 0;
    bool have = false;
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        auto it = mChunks.find(chunkKey(cx, cz, world().dimId));
        if (it != mChunks.end() && it->second.present) {
            h    = it->second.heights[(wz & 15) * 16 + (wx & 15)];
            have = true;
        }
    }
    if (!have) return;
    for (size_t i = 0; i < mMulti.size(); ++i) {
        if (mMulti[i].x == wx && mMulti[i].z == wz) {
            mMulti.erase(mMulti.begin() + static_cast<long long>(i));
            return;
        }
    }
    mMulti.push_back(MultiPick{wx, h, wz});
}

void MapView::clearMulti() {
    int const n = static_cast<int>(mMulti.size());
    mMulti.clear();
    mMultiDrag      = false;
    mMultiDragAdded = 0;
    if (n > 0) diag::log("MapView: multi pick cleared %d -> total=0", n);
}

bool MapView::addMultiAt(int wx, int wz) {
    int  cx = wx >> 4, cz = wz >> 4;
    int  h    = 0;
    bool have = false;
    {
        std::lock_guard<std::mutex> lock(mCacheMutex);
        auto it = mChunks.find(chunkKey(cx, cz, world().dimId));
        if (it != mChunks.end() && it->second.present) {
            h    = it->second.heights[(wz & 15) * 16 + (wx & 15)];
            have = true;
        }
    }
    if (!have) return false;
    for (auto const& mp : mMulti) {
        if (mp.x == wx && mp.z == wz) return false;
    }
    mMulti.push_back(MultiPick{wx, h, wz});
    return true;
}

void MapView::selectChunkAt(int wx, int wz) {
    int cx = wx >> 4, cz = wz >> 4;
    setSelection(cx * 16, cz * 16, cx * 16 + 15, cz * 16 + 15);
    diag::log("MapView: double-click selects chunk (%d,%d)", cx, cz);
}

void MapView::resetView() {
    mFollow     = true;
    mFollowSnap = true;
    mZoom       = 4.0f;
    mZoomTarget = 4.0f;
    auto& w     = world();
    if (w.inWorld) {
        mCenterX = w.playerX;
        mCenterZ = w.playerZ;
    }
}

void MapView::selectBlock(int x, int y, int z) {
    mPicked     = Picked{true, x, y, z};
    mCenterX    = static_cast<float>(x) + 0.5f;
    mCenterZ    = static_cast<float>(z) + 0.5f;
    mFollow     = false;
    mFollowSnap = false;
    mZoomTarget = mZoom;
}

// ---------------------------------------------------------------------------
// 选区（PS 风格矩形选框：新建 / 加选 / 减选）
// ---------------------------------------------------------------------------

namespace {
SelOp makeRectOp(SelRect const& r, bool add) {
    SelOp op;
    op.r   = r;
    op.add = add;
    return op;
}
} // namespace

std::vector<SelOp> MapView::effectiveOps() const {
    std::vector<SelOp> out = mSelOps;
    if (mDragMode != DragMode::None) {
        if (mDragOp == DragMode::Replace) {
            out.clear();
            out.push_back(makeRectOp(mDragRect, true));
        } else if (mDragOp == DragMode::Add) {
            out.push_back(makeRectOp(mDragRect, true));
        } else {
            out.push_back(makeRectOp(mDragRect, false));
        }
    }
    return out;
}

void MapView::recomputeSelection() {
    // 精确合成当前选区（含正在拖拽的预览）：实际选中区域、紧包围框、格数都由 SelRegion 给出。
    // 纯矩形加/减合成，无面积上限；减到空区域时 valid=false。
    SelRegion const region = buildSelRegion(effectiveOps());
    if (!region.valid) {
        mSel = Selection{};
        return;
    }
    mSel.valid = true;
    mSel.x1    = region.bbox.x1;
    mSel.z1    = region.bbox.z1;
    mSel.x2    = region.bbox.x2;
    mSel.z2    = region.bbox.z2;
}

int MapView::selectionBlocks() const {
    if (mSelBlocksCacheVersion == mSelVersion) return mSelBlocksCache;
    SelRegion const region = buildSelRegion(effectiveOps());
    int             result = 0;
    if (region.valid) {
        result = region.count > static_cast<long long>(INT_MAX) ? -1 : static_cast<int>(region.count);
    }
    mSelBlocksCache        = result;
    mSelBlocksCacheVersion = mSelVersion;
    return result;
}

void MapView::setSelection(int x1, int z1, int x2, int z2) {
    mSelOps.clear();
    mSelOps.push_back(makeRectOp(normalizeSelRect(x1, z1, x2, z2), true));
    mDragMode  = DragMode::None;
    mDragCtrl  = false;
    mDragPending = false;
    mLastWasDrag = false;
    mMoveHover   = false;
    mMoveActive  = false;
    mMoveHoverT  = 0.0f;
    mMoveBaseOps.clear();
    ++mSelVersion;
    recomputeSelection();
}

void MapView::clearSelection() {
    mSelOps.clear();
    mDragMode  = DragMode::None;
    mDragCtrl  = false;
    mDragPending = false;
    mLastWasDrag = false;
    mMoveHover   = false;
    mMoveActive  = false;
    mMoveHoverT  = 0.0f;
    mMoveBaseOps.clear();
    ++mSelVersion;
    recomputeSelection();
}

void MapView::commitDrag() {
    if (mDragMode == DragMode::None) return;
    if (mDragOp == DragMode::Replace) {
        mSelOps.clear();
        mSelOps.push_back(makeRectOp(mDragRect, true));
    } else if (mDragOp == DragMode::Add) {
        mSelOps.push_back(makeRectOp(mDragRect, true));
    } else {
        mSelOps.push_back(makeRectOp(mDragRect, false));
    }
    mDragMode = DragMode::None;
    mDragCtrl = false;
    ++mSelVersion;
    recomputeSelection();
    SelRegion const region = buildSelRegion(mSelOps);
    diag::log(
        "MapView: selection ops=%zu (+%d/-%d) rect=(%d,%d)-(%d,%d) -> %s count=%lld",
        mSelOps.size(),
        [&] { int n = 0; for (auto const& o : mSelOps) n += o.add ? 1 : 0; return n; }(),
        [&] { int n = 0; for (auto const& o : mSelOps) n += o.add ? 0 : 1; return n; }(),
        mDragRect.x1,
        mDragRect.z1,
        mDragRect.x2,
        mDragRect.z2,
        region.valid ? "valid" : "empty",
        region.count
    );
}

void MapView::selectCrosshairBlock() {
    // 渲染线程不能直接调客户端游戏接口：请求快照，下一帧在 drawCanvas 中应用
    mPendingCrosshair = true;
    snap::requestCrosshair();
}

void MapView::applyCrosshairSnapshot() {
    if (!mPendingCrosshair) return;
    auto c = snap::crosshair();
    if (c.generation == mSeenCrosshairGen) return; // 快照还没更新
    mSeenCrosshairGen = c.generation;
    mPendingCrosshair = false;
    if (c.valid) {
        selectBlock(c.x, c.y, c.z);
        diag::log("MapView: crosshair pick (%d,%d,%d)", c.x, c.y, c.z);
    } else {
        diag::log("MapView: crosshair did not hit a block");
    }
}

// ---------------------------------------------------------------------------
// 选区交互自绘光标：状态判定与绘制
// ---------------------------------------------------------------------------

MapView::CursorState MapView::resolveCursorState(ImVec2 mouse, ImVec2 center, int mwx, int mwz) const {
    CursorState    st;
    ImGuiIO const& io = ImGui::GetIO();

    // 仅在悬停地图画布、或本帧仍由地图画布捕获的选区/移动拖拽期间替换光标；平移地图保持默认光标。
    bool const ownActive = mRightDown || mMoveActive || mDragMode != DragMode::None || mMultiDrag;
    if (mPanning) return st;
    if (!ImGui::IsMousePosValid(&io.MousePos)) return st;
    if (io.WantTextInput) return st;
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) return st;
    if (!(mHovered || ownActive)) return st;
    // 悬停时若有其它控件处于激活状态（如拖动页签/滑块），说明当前不是地图选区操作 → 不替换光标；
    // 本帧由画布捕获的拖拽（ownActive）除外（此时当前激活项就是地图画布的 InvisibleButton）。
    if (!ownActive && ImGui::IsAnyItemActive()) return st;

    st.show = true;

    // 1) 正在移动选区：保持移动光标直到松开（中途松开修饰键也不变）
    if (mMoveActive) {
        st.kind   = CursorKind::Move;
        st.active = true;
        return st;
    }
    // 2) 正在拖动框选：按开始时的操作保持加 / 减 / 普通十字到松开
    if (mDragMode != DragMode::None) {
        st.kind   = mDragMode == DragMode::Add ? CursorKind::Add
                  : mDragMode == DragMode::Subtract ? CursorKind::Subtract
                                                    : CursorKind::Select;
        st.active = true;
        return st;
    }
    // 3) Ctrl+拖动连续多选（橙色点）：不是加/减选框 → 普通十字，高亮显示
    if (mMultiDrag) {
        st.kind   = CursorKind::Select;
        st.active = true;
        return st;
    }
    // 4) 选择键已按下、尚未超过拖动阈值：按“此刻拖动会执行什么”推导，与 drawCanvas 里拖动开始的分支保持一致
    if (mRightDown) {
        if (!mRightSuppress && mDragPending) {
            if (mDragCtrl && !io.KeyShift && !io.KeyAlt) {
                st.kind = CursorKind::Select; // Ctrl+拖动 → 连续多选方块
            } else if (mDragCtrl) {
                st.kind = io.KeyAlt ? CursorKind::Subtract : CursorKind::Add; // Ctrl+Shift/Alt（未按在选区上）
            } else if (io.KeyShift) {
                st.kind = CursorKind::Add; // Shift 优先于 Alt（与拖动分支一致）
            } else if (io.KeyAlt) {
                st.kind = CursorKind::Subtract;
            } else {
                st.kind = mSelMode == SelMode::Add ? CursorKind::Add
                        : mSelMode == SelMode::Subtract ? CursorKind::Subtract
                                                        : CursorKind::Select;
            }
            return st;
        }
        // 双击选整区块等不会产生框选的按下 → 普通十字（即使按着 Shift/Alt 也不显示加/减号）
        st.kind = CursorKind::Select;
        return st;
    }

    // 5) 悬停（选择键未按下）：按按下后实际会执行的操作推导
    bool const ctrlMoveMod = io.KeyCtrl && (io.KeyShift || io.KeyAlt);
    // Ctrl+Shift/Alt 悬停在选区（内部或轮廓 8px 内）上 → 按住即可整体移动选区。
    // 优先用本帧交互块算好的 mMoveHover；刚结束移动/框选的那一帧它尚未刷新，这里按同样规则补算一次。
    bool overSel = ctrlMoveMod && mMoveHover;
    if (!overSel && ctrlMoveMod && !mSelOps.empty()) {
        SelRegion const region = buildSelRegion(mSelOps);
        if (region.valid) overSel = mouseOverSelection(region, mouse, center, mZoom, mCenterX, mCenterZ, mwx, mwz);
    }
    if (overSel) {
        st.kind = CursorKind::Move;
        return st;
    }
    if (io.KeyCtrl) {
        // Ctrl+Shift/Alt 未按在选区上 → 加/减选框（Alt 优先，与拖动分支一致）；仅 Ctrl → 多点选择
        st.kind = (io.KeyShift || io.KeyAlt) ? (io.KeyAlt ? CursorKind::Subtract : CursorKind::Add)
                                             : CursorKind::Select;
    } else if (io.KeyShift) {
        st.kind = CursorKind::Add;
    } else if (io.KeyAlt) {
        st.kind = CursorKind::Subtract;
    } else {
        st.kind = mSelMode == SelMode::Add ? CursorKind::Add
                : mSelMode == SelMode::Subtract ? CursorKind::Subtract
                                                : CursorKind::Select;
    }
    return st;
}

float MapView::cursorScale() const {
    return std::clamp(
        UiTheme::getInstance().settings().cursorScale,
        UiTheme::kMinCursorScale,
        UiTheme::kMaxCursorScale
    );
}

// 预览与运行时共用同一套矢量绘制：热点（origin）仍锚定在传入的 center 上，缩放只围绕热点放大。
void MapView::drawCursorPreview(ImDrawList* dl, ImVec2 center, int kind, float scale, bool glow) {
    if (!dl) return;

    CursorPaint p;
    p.dl     = dl;
    p.origin = ImVec2(std::floor(center.x), std::floor(center.y)); // 热点对齐整像素，轴对齐笔画保持锐利
    p.scale  = std::clamp(scale, 0.25f, 4.0f);
    p.glowOn = glow;
    p.glow   = glow ? UiTheme::getInstance().accentU32(0.45f) : 0u;

    switch (kind) {
    case 3: // 移动选区
        drawMoveCursor(p);
        break;
    case 1: // 加选
        drawCrosshairCursor(p, 1);
        break;
    case 2: // 减选
        drawCrosshairCursor(p, -1);
        break;
    case 0: // 选区（普通十字）
    default:
        drawCrosshairCursor(p, 0);
        break;
    }
}

void MapView::drawSelectionCursor(CursorState const& state, ImVec2 mouse) const {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl) return;

    // 设置里的 cursorScale 与拖动中的 1.08× 高亮放大相乘；热点（origin = 鼠标坐标）不变，保持锚定在鼠标处
    float const scale = (state.active ? 1.08f : 1.0f) * cursorScale();
    switch (state.kind) {
    case CursorKind::Move:
        drawCursorPreview(dl, mouse, 3, scale, state.active);
        break;
    case CursorKind::Add:
        drawCursorPreview(dl, mouse, 1, scale, state.active);
        break;
    case CursorKind::Subtract:
        drawCursorPreview(dl, mouse, 2, scale, state.active);
        break;
    case CursorKind::Select:
    default:
        drawCursorPreview(dl, mouse, 0, scale, state.active);
        break;
    }
}

void MapView::drawCanvas(ImVec2 rectMin, ImVec2 rectMax, bool hovered) {
    mLastRectMin = rectMin;
    mLastRectMax = rectMax;
    mHovered     = hovered;

    // 应用准星方块快照（按钮请求 → 游戏线程采集 → 这里生效）
    applyCrosshairSnapshot();

    // 平滑缩放：界面动画开启时以鼠标为锚点逐帧 lerp 到目标缩放；关闭时立即到位
    {
        bool const anim = UiTheme::getInstance().animMap();
        if (!anim) {
            mZoom = mZoomTarget;
        } else if (mZoom != mZoomTarget) {
            ImVec2 const c((rectMin.x + rectMax.x) * 0.5f, (rectMin.y + rectMax.y) * 0.5f);
            ImVec2       m = ImGui::GetIO().MousePos;
            if (!mHovered) m = c; // 鼠标不在画布内时以画布中心为锚点
            float const wx = mCenterX + (m.x - c.x) / mZoom;
            float const wz = mCenterZ + (m.y - c.y) / mZoom;
            float const k  = 1.0f - std::exp(-UiTheme::getInstance().dt() * 18.0f);
            float       nz = mZoom + (mZoomTarget - mZoom) * k;
            if (std::fabs(nz - mZoomTarget) < 0.02f) nz = mZoomTarget;
            mZoom    = std::clamp(nz, 1.0f, 64.0f);
            mCenterX = wx - (m.x - c.x) / mZoom;
            mCenterZ = wz - (m.y - c.y) / mZoom;
        }
    }

    // 平移 / 选取按钮：设置「地图左右键互换」开启时互换（仅地图内）
    bool const        swapButtons = UiTheme::getInstance().settings().swapMapButtons;
    int const         panBtn      = swapButtons ? ImGuiMouseButton_Right : ImGuiMouseButton_Left;
    int const         selBtn      = swapButtons ? ImGuiMouseButton_Left : ImGuiMouseButton_Right;
    char const* const selBtnName  = swapButtons ? "左键" : "右键";

    // 平移键拖拽平移地图（平移键被 InvisibleButton 捕获，不会拖动窗口）
    if (mHovered && ImGui::IsMouseClicked(panBtn)) mPanning = true;
    if (mPanning) {
        if (ImGui::IsMouseDown(panBtn)) {
            ImVec2 const d = ImGui::GetIO().MouseDelta;
            if (d.x != 0.0f || d.y != 0.0f) {
                mCenterX -= d.x / mZoom;
                mCenterZ -= d.y / mZoom;
                mFollow = false;
            }
        } else {
            mPanning = false;
        }
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(rectMin, rectMax, IM_COL32(8, 10, 15, 255));

    if (!world().inWorld) {
        dl->AddText(ImVec2(rectMin.x + 10.0f, rectMin.y + 8.0f), IM_COL32(160, 160, 160, 255), "未在世界中");
        return;
    }

    // 地图内容裁剪在画布内
    dl->PushClipRect(rectMin, rectMax, true);

    const float zoom = mZoom;
    ImVec2      center((rectMin.x + rectMax.x) * 0.5f, (rectMin.y + rectMax.y) * 0.5f);

    ImVec2 const& mouse = ImGui::GetIO().MousePos;
    int const     mwx   = static_cast<int>(std::floor(mCenterX + (mouse.x - center.x) / zoom));
    int const     mwz   = static_cast<int>(std::floor(mCenterZ + (mouse.y - center.y) / zoom));

    // 选择键操作（PS 风格矩形选框）：点选方块 / 双击选整区块 / 拖动框选（新建/加选/减选）/
    // Ctrl+选择键单击 = 多点选（切换）/ Ctrl+选择键拖动 = 连续多选方块（沿路径添加橙色点，不再加选框）
    // Ctrl+Shift/Alt+选择键拖动（未按在选区上）= 加选框 / 减选框
    // Ctrl+Shift 或 Ctrl+Alt + 选择键按住选区拖动 = 整体平移选区（不改变形状；悬停/拖动时边框加粗发光并有动画）
    {
        auto const& io   = ImGui::GetIO();
        bool const  down = ImGui::IsMouseDown(selBtn);
        auto        modeToDrag = [](SelMode m) {
            return m == SelMode::Add ? DragMode::Add : (m == SelMode::Subtract ? DragMode::Subtract : DragMode::Replace);
        };
        bool const ctrlMoveMod = io.KeyCtrl && (io.KeyShift || io.KeyAlt);

        // Ctrl+选择键拖动连续多选：沿两格之间的直线（Bresenham）把经过的方块加入 mMulti（仅添加，不取消已有点）
        auto addMultiLine = [&](int x0, int z0, int x1, int z1) {
            int const dx = std::abs(x1 - x0), dz = std::abs(z1 - z0);
            int const sx = x0 < x1 ? 1 : -1, sz = z0 < z1 ? 1 : -1;
            int       err = dx - dz;
            for (;;) {
                if (addMultiAt(x0, z0)) ++mMultiDragAdded;
                if (x0 == x1 && z0 == z1) break;
                int const e2 = err * 2;
                if (e2 > -dz) {
                    err -= dz;
                    x0 += sx;
                }
                if (e2 < dx) {
                    err += dx;
                    z0 += sz;
                }
            }
        };

        // 选区平移：按住 Ctrl+Shift/Alt 且鼠标在选区（内部或轮廓 8px 内）→ 加粗发光提示
        SelRegion hitRegion;
        bool      hitRegionValid = false;
        bool      overSel        = false;
        if (ctrlMoveMod && mHovered && !mMoveActive && !mRightDown && mDragMode == DragMode::None && !mSelOps.empty()) {
            hitRegion      = buildSelRegion(mSelOps);
            hitRegionValid = hitRegion.valid;
            if (hitRegionValid) overSel = mouseOverSelection(hitRegion, mouse, center, zoom, mCenterX, mCenterZ, mwx, mwz);
        }
        mMoveHover = overSel;
        float const targetT = (mMoveHover || mMoveActive) ? 1.0f : 0.0f;
        if (!UiTheme::getInstance().animMarch()) {
            mMoveHoverT = targetT;
        } else {
            float const k = 1.0f - std::exp(-UiTheme::getInstance().dt() * 16.0f);
            mMoveHoverT += (targetT - mMoveHoverT) * k;
            if (std::fabs(targetT - mMoveHoverT) < 0.01f) mMoveHoverT = targetT;
        }

        if (!down) {
            // 松手：结束本次选择键交互
            if (mMoveActive) {
                // 提交选区平移（拖动过程中 mSelOps 已按整格偏移实时更新）
                mMoveActive    = false;
                mRightDown     = false;
                mDragPending   = false;
                mRightSuppress = false;
                mDragCtrl      = false;
                mLastWasDrag   = true;
                SelRegion const region = buildSelRegion(mSelOps);
                diag::log(
                    "MapView: selection moved dx=%+d dz=%+d ops=%zu rect=(%d,%d)-(%d,%d) -> %s count=%lld",
                    mMoveDx,
                    mMoveDz,
                    mSelOps.size(),
                    region.valid ? region.bbox.x1 : 0,
                    region.valid ? region.bbox.z1 : 0,
                    region.valid ? region.bbox.x2 : 0,
                    region.valid ? region.bbox.z2 : 0,
                    region.valid ? "valid" : "empty",
                    region.count
                );
                mMoveDx     = 0;
                mMoveDz     = 0;
                mMoveBaseOps.clear();
            } else if (mDragMode != DragMode::None) {
                commitDrag();
                mLastWasDrag = true;
            } else if (mMultiDrag) {
                // Ctrl+选择键拖动多选结束：保留已添加的橙色点（单击已有点仍可取消）
                mLastWasDrag = true;
                diag::log("MapView: multi pick drag added %d -> total=%zu", mMultiDragAdded, mMulti.size());
            } else if (mDragPending && !mRightSuppress) {
                if (mDragCtrl) toggleMultiAt(mwx, mwz); // Ctrl+选择键单击 → 多点选择（HSA 批量刷新点）
                else pickBlockAt(mwx, mwz);             // 未拖动 → 点击选方块
                mLastWasDrag = false;
            }
            mDragPending    = false;
            mRightSuppress  = false;
            mRightDown      = false;
            mDragCtrl       = false;
            mMultiDrag      = false;
        } else if (mHovered && ImGui::IsMouseClicked(selBtn)) {
            // 刚按下
            mRightDown     = true;
            mRightDownPos  = mouse;
            mDragPending   = false;
            mRightSuppress = false;
            mDragCtrl      = io.KeyCtrl;
            if (ctrlMoveMod && hitRegionValid && overSel) {
                // Ctrl+Shift / Ctrl+Alt + 选择键按住选区 → 整体移动选区（不改变形状）
                mMoveActive     = true;
                mMoveBaseOps    = mSelOps;
                mMovePressMouse = mouse;
                mMoveDx         = 0;
                mMoveDz         = 0;
                mDragCtrl       = false;
                mRightSuppress  = true;
            } else if (!io.KeyCtrl && !mLastWasDrag && ImGui::GetMouseClickedCount(selBtn) >= 2) {
                // 双击选择键（不按 Ctrl、且上一次不是框选/移动）：快速选中整个区块
                pickBlockAt(mwx, mwz);
                selectChunkAt(mwx, mwz);
                mRightSuppress = true;
                mDragCtrl      = false;
                mLastWasDrag   = false;
            } else {
                // 先挂起：未拖动 → 点击；移动超过 4px → 拖动框选
                mDragPending = true;
                mDragX0      = mwx;
                mDragZ0      = mwz;
                mDragRect    = normalizeSelRect(mwx, mwz, mwx, mwz);
            }
        } else if (mMoveActive) {
            // 按住拖动选区：按整格平移（不改变形状），实时重建选区
            int const dx = static_cast<int>(std::lround((mouse.x - mMovePressMouse.x) / zoom));
            int const dz = static_cast<int>(std::lround((mouse.y - mMovePressMouse.y) / zoom));
            if (dx != mMoveDx || dz != mMoveDz) {
                mMoveDx = dx;
                mMoveDz = dz;
                mSelOps = translatedOps(mMoveBaseOps, dx, dz);
                ++mSelVersion;
                recomputeSelection();
            }
        } else if (mRightDown && !mRightSuppress) {
            // 按住：移动超过 4px → 开始拖动框选
            if (mDragPending) {
                float const dx = mouse.x - mRightDownPos.x;
                float const dy = mouse.y - mRightDownPos.y;
                if (dx * dx + dy * dy > 16.0f) {
                    mDragPending = false;
                    if (mDragCtrl && !io.KeyShift && !io.KeyAlt) {
                        // Ctrl+选择键拖动 = 连续多选方块（橙色点），不做加选框
                        mMultiDrag      = true;
                        mMultiDragLastX = mDragX0;
                        mMultiDragLastZ = mDragZ0;
                        mMultiDragAdded = 0;
                        mLastWasDrag    = true;
                    } else {
                        if (mDragCtrl) {
                            // Ctrl+Shift/Alt+选择键拖动（未按在选区上）：仍作为加选框 / 减选框兜底
                            // （Ctrl+Shift/Alt 按在选区上时由上面的「移动选区」接管）
                            mDragOp = io.KeyAlt ? DragMode::Subtract : DragMode::Add;
                        } else {
                            mDragOp = io.KeyShift ? DragMode::Add : (io.KeyAlt ? DragMode::Subtract : modeToDrag(mSelMode));
                        }
                        mDragMode = mDragOp;
                        ++mSelVersion;
                        recomputeSelection();
                    }
                }
            }
            if (mMultiDrag) {
                // 拖动中：把从上次所在格到当前格之间的路径全部加入多选（快速拖动也不漏格）
                addMultiLine(mMultiDragLastX, mMultiDragLastZ, mwx, mwz);
                mMultiDragLastX = mwx;
                mMultiDragLastZ = mwz;
            }
            if (mDragMode != DragMode::None) {
                mDragRect = normalizeSelRect(mDragX0, mDragZ0, mwx, mwz);
                ++mSelVersion;
                recomputeSelection();
            }
        }
    }

    float halfW = (rectMax.x - rectMin.x) * 0.5f / zoom;
    float halfH = (rectMax.y - rectMin.y) * 0.5f / zoom;

    int minCX = static_cast<int>(std::floor((mCenterX - halfW) / 16.0f));
    int maxCX = static_cast<int>(std::floor((mCenterX + halfW) / 16.0f));
    int minCZ = static_cast<int>(std::floor((mCenterZ - halfH) / 16.0f));
    int maxCZ = static_cast<int>(std::floor((mCenterZ + halfH) / 16.0f));

    for (int cx = minCX; cx <= maxCX; ++cx) {
        for (int cz = minCZ; cz <= maxCZ; ++cz) {
            ChunkColors copy;
            bool        have = false;
            {
                std::lock_guard<std::mutex> lock(mCacheMutex);
                auto it = mChunks.find(chunkKey(cx, cz, world().dimId));
                if (it != mChunks.end() && it->second.present) {
                    copy = it->second;
                    have = true;
                }
            }

            if (!have) {
                ImVec2 p0 = project(cx * 16.0f, cz * 16.0f, center, zoom);
                ImVec2 p1 = project(cx * 16.0f + 16.0f, cz * 16.0f + 16.0f, center, zoom);
                if (p1.x < rectMin.x || p0.x > rectMax.x || p1.y < rectMin.y || p0.y > rectMax.y) continue;
                dl->AddRectFilled(p0, p1, IM_COL32(22, 25, 32, 255));
                continue;
            }

            for (int z = 0; z < 16; ++z) {
                for (int x = 0; x < 16; ++x) {
                    uint32_t rgba = mShowBiomeColors ? copy.biomeRgba[z * 16 + x] : copy.rgba[z * 16 + x];
                    if ((rgba & 0xFF000000u) == 0) continue; // 占位符/无数据
                    ImVec2 p0 = project(cx * 16.0f + x, cz * 16.0f + z, center, zoom);
                    ImVec2 p1 = project(cx * 16.0f + x + 1.0f, cz * 16.0f + z + 1.0f, center, zoom);
                    if (p1.x < rectMin.x || p0.x > rectMax.x || p1.y < rectMin.y || p0.y > rectMax.y) continue;
                    dl->AddRectFilled(p0, p1, rgba);
                }
            }
        }
    }

    // ---- 「加载范围」叠加层：标出玩家可加载/可编辑的区块（服务端已加载；范围外压暗 + 边界 + 已加载区淡绿）----
    {
        ops::LoadRange const lr   = mShowLoadRange ? ops::loadRange() : ops::LoadRange{};
        bool const           have = mShowLoadRange && lr.valid && lr.dim == world().dimId;
        if (have) {
            int const  side = lr.radius * 2 + 1;
            auto       loadedAt = [&](int cx, int cz) -> bool {
                int const dx = cx - lr.cx;
                int const dz = cz - lr.cz;
                if (dx < -lr.radius || dx > lr.radius || dz < -lr.radius || dz > lr.radius) return false;
                return lr.bits[static_cast<size_t>(dz + lr.radius) * side + (dx + lr.radius)] != 0;
            };
            for (int cx = minCX; cx <= maxCX; ++cx) {
                for (int cz = minCZ; cz <= maxCZ; ++cz) {
                    ImVec2 p0 = project(cx * 16.0f, cz * 16.0f, center, zoom);
                    ImVec2 p1 = project(cx * 16.0f + 16.0f, cz * 16.0f + 16.0f, center, zoom);
                    if (p1.x < rectMin.x || p0.x > rectMax.x || p1.y < rectMin.y || p0.y > rectMax.y) continue;
                    if (loadedAt(cx, cz)) {
                        dl->AddRectFilled(p0, p1, IM_COL32(70, 200, 120, 20));
                    } else {
                        dl->AddRectFilled(p0, p1, IM_COL32(4, 6, 10, 156));
                    }
                }
            }
            // 边界：已加载区块与范围外/未加载相邻的边
            ImU32 const bcol = IM_COL32(80, 225, 140, 235);
            for (int cx = minCX; cx <= maxCX; ++cx) {
                for (int cz = minCZ; cz <= maxCZ; ++cz) {
                    if (!loadedAt(cx, cz)) continue;
                    ImVec2 p0 = project(cx * 16.0f, cz * 16.0f, center, zoom);
                    ImVec2 p1 = project(cx * 16.0f + 16.0f, cz * 16.0f + 16.0f, center, zoom);
                    if (p1.x < rectMin.x || p0.x > rectMax.x || p1.y < rectMin.y || p0.y > rectMax.y) continue;
                    if (!loadedAt(cx - 1, cz)) dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p0.x, p1.y), bcol, 2.2f);
                    if (!loadedAt(cx + 1, cz)) dl->AddLine(ImVec2(p1.x, p0.y), ImVec2(p1.x, p1.y), bcol, 2.2f);
                    if (!loadedAt(cx, cz - 1)) dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p1.x, p0.y), bcol, 2.2f);
                    if (!loadedAt(cx, cz + 1)) dl->AddLine(ImVec2(p0.x, p1.y), ImVec2(p1.x, p1.y), bcol, 2.2f);
                }
            }
        }
    }

    // 区块网格（略微加粗）
    if (mShowGrid && zoom >= 1.4f) {
        uint32_t const col = zoom >= 4.0f ? IM_COL32(104, 112, 130, 155) : IM_COL32(86, 94, 112, 95);
        float const    th  = zoom >= 4.0f ? 1.8f : 1.4f;
        for (int cx = minCX; cx <= maxCX; ++cx) {
            ImVec2 p = project(cx * 16.0f, 0.0f, center, zoom);
            dl->AddLine(ImVec2(p.x, rectMin.y), ImVec2(p.x, rectMax.y), col, th);
        }
        for (int cz = minCZ; cz <= maxCZ; ++cz) {
            ImVec2 p = project(0.0f, cz * 16.0f, center, zoom);
            dl->AddLine(ImVec2(rectMin.x, p.y), ImVec2(rectMax.x, p.y), col, th);
        }
    }
    // 方块网格（放大后）
    if (mShowGrid && zoom >= 9.0f) {
        uint32_t const col = IM_COL32(255, 255, 255, 26);
        for (int cx = minCX; cx <= maxCX; ++cx) {
            for (int bx = 0; bx <= 16; ++bx) {
                ImVec2 p = project(cx * 16.0f + bx, 0.0f, center, zoom);
                dl->AddLine(ImVec2(p.x, rectMin.y), ImVec2(p.x, rectMax.y), col);
            }
        }
        for (int cz = minCZ; cz <= maxCZ; ++cz) {
            for (int bz = 0; bz <= 16; ++bz) {
                ImVec2 p = project(0.0f, cz * 16.0f + bz, center, zoom);
                dl->AddLine(ImVec2(rectMin.x, p.y), ImVec2(rectMax.x, p.y), col);
            }
        }
    }
    // 区块坐标标注：按缩放自动稀疏（保证标签间距 ≥64px），缩小后不再重叠成乱码
    if (mShowCoords && zoom >= 0.75f && zoom <= 16.0f) {
        int const step = std::max(1, static_cast<int>(std::ceil(64.0f / (16.0f * zoom))));
        for (int cx = minCX; cx <= maxCX; ++cx) {
            if (((cx % step) + step) % step != 0) continue;
            for (int cz = minCZ; cz <= maxCZ; ++cz) {
                if (((cz % step) + step) % step != 0) continue;
                ImVec2 p0 = project(cx * 16.0f, cz * 16.0f, center, zoom);
                if (p0.x < rectMin.x - 8.0f || p0.x > rectMax.x || p0.y < rectMin.y - 8.0f || p0.y > rectMax.y) continue;
                char b[32];
                std::snprintf(b, sizeof(b), "%d, %d", cx, cz);
                dl->AddText(ImVec2(p0.x + 3.0f, p0.y + 2.0f), IM_COL32(176, 184, 200, 170), b);
            }
        }
    }

    // 选区：按矩形加/减运算实时合成精确区域（可带洞/任意直角多边形）——
    // 选中区域高亮填充，沿真实轮廓（外轮廓 + 洞）画 PS 风格黑白流动虚线；拖动中实时显示合成结果
    float const      nowTime = static_cast<float>(ImGui::GetTime());
    float const      selBold    = std::clamp(mMoveHoverT, 0.0f, 1.0f); // 选区可移动/拖动中 → 边框加粗发光
    bool const       selMoving  = mMoveActive;
    SelRegion const  region  = buildSelRegion(effectiveOps());
    if (region.valid) {
        int const fillA = static_cast<int>(58.0f + 28.0f * selBold);
        for (auto const& r : region.fills) {
            ImVec2 p0 = project(static_cast<float>(r.x1), static_cast<float>(r.z1), center, zoom);
            ImVec2 p1 = project(static_cast<float>(r.x2 + 1), static_cast<float>(r.z2 + 1), center, zoom);
            if (p1.x < rectMin.x || p0.x > rectMax.x || p1.y < rectMin.y || p0.y > rectMax.y) continue;
            dl->AddRectFilled(p0, p1, IM_COL32(96, 176, 255, fillA));
        }
        for (auto const& e : region.edges) {
            ImVec2 p0 = project(static_cast<float>(e.x1), static_cast<float>(e.z1), center, zoom);
            ImVec2 p1 = project(static_cast<float>(e.x2), static_cast<float>(e.z2), center, zoom);
            // 与画布求交后再画：超大选区在屏幕外的边不逐段生成虚线
            if (e.z1 == e.z2) {
                float const y = p0.y;
                if (y < rectMin.y - 8.0f || y > rectMax.y + 8.0f) continue;
                float const x0 = std::max(std::min(p0.x, p1.x), rectMin.x - 8.0f);
                float const x1 = std::min(std::max(p0.x, p1.x), rectMax.x + 8.0f);
                if (x1 - x0 < 0.5f) continue;
                drawMarchingSegment(dl, ImVec2(x0, y), ImVec2(x1, y), nowTime, selBold, selMoving);
            } else {
                float const x = p0.x;
                if (x < rectMin.x - 8.0f || x > rectMax.x + 8.0f) continue;
                float const y0 = std::max(std::min(p0.y, p1.y), rectMin.y - 8.0f);
                float const y1 = std::min(std::max(p0.y, p1.y), rectMax.y + 8.0f);
                if (y1 - y0 < 0.5f) continue;
                drawMarchingSegment(dl, ImVec2(x, y0), ImVec2(x, y1), nowTime, selBold, selMoving);
            }
        }
    }
    // 拖拽中的矩形选框：蓝色 = 新建 / 加选，红色 = 减选（结果区域已在上方实时合成显示）
    if (mDragMode != DragMode::None) {
        ImVec2 p0 = project(static_cast<float>(mDragRect.x1), static_cast<float>(mDragRect.z1), center, zoom);
        ImVec2 p1 = project(static_cast<float>(mDragRect.x2 + 1), static_cast<float>(mDragRect.z2 + 1), center, zoom);
        if (mDragOp == DragMode::Subtract) {
            dl->AddRectFilled(p0, p1, IM_COL32(255, 80, 80, 58));
            dl->AddRect(p0, p1, IM_COL32(255, 130, 130, 255), 0.0f, 0, 2.5f);
        } else {
            dl->AddRectFilled(p0, p1, IM_COL32(90, 160, 255, 38));
            dl->AddRect(p0, p1, IM_COL32(160, 210, 255, 255), 0.0f, 0, 2.5f);
        }
    }

    // 多选拖动提示：显示本次已添加的点数（橙色，与多点标记同色）
    if (mHovered && mMultiDrag) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "多选方块：本次已添加 %d 个点（松开结束；单击已有点可取消）", mMultiDragAdded);
        ImVec2 const ts = ImGui::CalcTextSize(buf);
        ImVec2       p(mouse.x + 16.0f, mouse.y + 18.0f);
        p.x = std::clamp(p.x, rectMin.x + 6.0f, std::max(rectMin.x + 6.0f, rectMax.x - ts.x - 20.0f));
        p.y = std::clamp(p.y, rectMin.y + 6.0f, std::max(rectMin.y + 6.0f, rectMax.y - ts.y - 16.0f));
        ImVec2 const q0(p.x - 7.0f, p.y - 4.0f);
        ImVec2 const q1(p.x + ts.x + 7.0f, p.y + ts.y + 4.0f);
        dl->AddRectFilled(q0, q1, IM_COL32(26, 18, 8, 232), 5.0f);
        dl->AddRect(q0, q1, IM_COL32(255, 180, 80, 220), 5.0f, 0, 1.4f);
        dl->AddText(p, IM_COL32(255, 236, 200, 255), buf);
    }

    // 选区平移提示：悬停可拖动时显示操作提示；拖动中显示整格偏移
    if (mHovered && (mMoveActive || mMoveHover)) {
        char buf[128];
        if (mMoveActive) {
            std::snprintf(buf, sizeof(buf), "移动选区  Δx=%+d  Δz=%+d（松开确定）", mMoveDx, mMoveDz);
        } else {
            std::snprintf(buf, sizeof(buf), "按住%s拖动可移动选区（Ctrl+Shift / Ctrl+Alt）", selBtnName);
        }
        ImVec2 const ts = ImGui::CalcTextSize(buf);
        // 移动光标右下角带虚线小选框（约到 +30px）：提示框默认右移避让，右侧放不下时改放光标左侧 / 下方
        float const  maxPX = rectMax.x - ts.x - 20.0f;
        ImVec2       p(mouse.x + 40.0f, mouse.y + 18.0f);
        if (p.x > maxPX) {
            float const leftPX = mouse.x - ts.x - 34.0f;
            if (leftPX >= rectMin.x + 6.0f) p.x = leftPX;
            else p.y = mouse.y + 40.0f; // 画布较窄、左右都放不下 → 放光标下方
        }
        p.x = std::clamp(p.x, rectMin.x + 6.0f, std::max(rectMin.x + 6.0f, maxPX));
        p.y = std::clamp(p.y, rectMin.y + 6.0f, std::max(rectMin.y + 6.0f, rectMax.y - ts.y - 16.0f));
        ImVec2 const q0(p.x - 7.0f, p.y - 4.0f);
        ImVec2 const q1(p.x + ts.x + 7.0f, p.y + ts.y + 4.0f);
        dl->AddRectFilled(q0, q1, IM_COL32(10, 12, 18, 228), 5.0f);
        dl->AddRect(q0, q1, IM_COL32(96, 176, 255, static_cast<int>(110.0f + 110.0f * selBold)), 5.0f, 0, 1.4f);
        dl->AddText(p, IM_COL32(236, 238, 244, 255), buf);
    }

    // 选中方块高亮
    if (mPicked.valid) {
        ImVec2 p0 = project(static_cast<float>(mPicked.x), static_cast<float>(mPicked.z), center, zoom);
        ImVec2 p1 = project(static_cast<float>(mPicked.x + 1), static_cast<float>(mPicked.z + 1), center, zoom);
        dl->AddRect(p0, p1, IM_COL32(255, 220, 60, 255), 0.0f, 0, 1.5f);
    }

    // 多点选择标记（Ctrl+右键）
    for (auto const& mp : mMulti) {
        ImVec2 p0 = project(static_cast<float>(mp.x), static_cast<float>(mp.z), center, zoom);
        ImVec2 p1 = project(static_cast<float>(mp.x + 1), static_cast<float>(mp.z + 1), center, zoom);
        dl->AddRectFilled(p0, p1, IM_COL32(255, 150, 40, 130));
        dl->AddRect(p0, p1, IM_COL32(255, 200, 90, 255), 0.0f, 0, 1.5f);
    }

    // 悬停方块信息
    mHover = HoverInfo{};
    if (mHovered) {
        int const hcx = mwx >> 4;
        int const hcz = mwz >> 4;
        std::lock_guard<std::mutex> lock(mCacheMutex);
        auto it = mChunks.find(chunkKey(hcx, hcz, world().dimId));
        if (it != mChunks.end() && it->second.present) {
            int const idx = (mwz & 15) * 16 + (mwx & 15);
            if (it->second.rgba[idx] != 0) {
                mHover.valid   = true;
                mHover.x       = mwx;
                mHover.z       = mwz;
                mHover.y       = it->second.heights[idx];
                mHover.biomeId = it->second.biomeIds[idx];
                uint16_t ni    = it->second.nameIdx[idx];
                if (ni > 0 && ni <= mBlockNames.size()) mHover.blockName = mBlockNames[ni - 1];
            }
        }
    }
    if (mHover.valid) {
        ImVec2 p0 = project(static_cast<float>(mHover.x), static_cast<float>(mHover.z), center, zoom);
        ImVec2 p1 = project(static_cast<float>(mHover.x + 1), static_cast<float>(mHover.z + 1), center, zoom);
        dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 230), 0.0f, 0, 1.5f);
    }

    // 玩家标记
    ImVec2 pp = project(world().playerX, world().playerZ, center, zoom);
    dl->AddCircleFilled(pp, 6.0f, IM_COL32(16, 18, 24, 220));
    dl->AddCircleFilled(pp, 4.0f, IM_COL32(235, 70, 70, 255));
    dl->AddCircle(pp, 4.5f, IM_COL32(255, 255, 255, 200), 0, 1.2f);

    // 「加载范围」图例（右上角）
    if (mShowLoadRange) {
        ops::LoadRange const lr   = ops::loadRange();
        bool const           have = lr.valid && lr.dim == world().dimId;
        char                 line1[192];
        if (have) {
            int const ext = std::max(std::abs(lr.minDx), std::max(std::abs(lr.maxDx), std::max(std::abs(lr.minDz), std::abs(lr.maxDz))));
            std::snprintf(
                line1,
                sizeof(line1),
                "可加载 / 可编辑范围：服务端已加载 %d 区块（中心 (%d, %d)，约 ±%d 区块）",
                lr.count,
                lr.cx,
                lr.cz,
                ext
            );
        } else {
            std::snprintf(line1, sizeof(line1), "可加载 / 可编辑范围：正在扫描服务端已加载区块…");
        }
        char const* line2 = "范围外区块无法修改；范围随玩家位置与加载设置（模拟/渲染距离）变化";
        ImVec2 const ts1  = ImGui::CalcTextSize(line1);
        ImVec2 const ts2  = ImGui::CalcTextSize(line2);
        float const  bw   = std::max(ts1.x, ts2.x) + 16.0f;
        float const  bh   = ts1.y + ts2.y + 14.0f;
        ImVec2 const bp(rectMax.x - bw - 8.0f, rectMin.y + 8.0f);
        dl->AddRectFilled(bp, ImVec2(bp.x + bw, bp.y + bh), IM_COL32(8, 12, 16, 208), 5.0f);
        dl->AddRect(bp, ImVec2(bp.x + bw, bp.y + bh), IM_COL32(80, 225, 140, 175), 5.0f, 0, 1.2f);
        dl->AddText(ImVec2(bp.x + 8.0f, bp.y + 6.0f), IM_COL32(120, 235, 165, 255), line1);
        dl->AddText(ImVec2(bp.x + 8.0f, bp.y + 6.0f + ts1.y), IM_COL32(206, 214, 226, 235), line2);
    }

    // 悬停信息条（左下角）
    {
        dl->PopClipRect();
        char buf[384];
        if (mHover.valid) {
            std::string const bname = ops::biomeDisplayName(ops::biomeName(mHover.biomeId));
            std::snprintf(
                buf,
                sizeof(buf),
                "(%d, %d, %d)   群系: %s [id %d]   方块: %s",
                mHover.x,
                mHover.y,
                mHover.z,
                bname.c_str(),
                mHover.biomeId,
                mHover.blockName.c_str()
            );
        } else {
            std::snprintf(buf, sizeof(buf), "(%d, ~, %d)", mwx, mwz);
        }
        ImVec2 ts = ImGui::CalcTextSize(buf);
        ImVec2 p(rectMin.x + 8.0f, rectMax.y - ts.y - 10.0f);
        dl->AddRectFilled(
            ImVec2(p.x - 5.0f, p.y - 3.0f),
            ImVec2(p.x + ts.x + 5.0f, p.y + ts.y + 3.0f),
            IM_COL32(10, 12, 18, 205),
            4.0f
        );
        dl->AddText(ImVec2(p.x, p.y), IM_COL32(232, 234, 240, 255), buf);
    }

    // 画布边框
    dl->AddRect(rectMin, rectMax, IM_COL32(70, 76, 90, 255), 0.0f, 0, 1.0f);

    // ---- 选区交互自绘光标（前景层，覆盖窗口与地图内容）----
    // 仅在悬停地图画布（或本帧由画布捕获的选区/移动拖拽）时替换 ImGui 软件光标；
    // 离开画布或操作结束时不再调用 SetMouseCursor，下一帧自动恢复默认光标。
    {
        CursorState const cursor = resolveCursorState(mouse, center, mwx, mwz);
        if (cursor.show) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_None); // 隐藏软件光标，避免默认箭头与自绘光标叠在一起
            drawSelectionCursor(cursor, mouse);
        }
    }

    handleWheel();
}

} // namespace bedieditor
