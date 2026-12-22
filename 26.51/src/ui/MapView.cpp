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

// PS 风格黑白动态选框：黑色粗底框 + 流动的白色虚线段（沿路径按屏幕像素切分）
void drawMarchingPath(ImDrawList* dl, ImVec2 const* pts, size_t count, bool closed, float time) {
    if (count < 2) return;
    std::vector<ImVec2> path(pts, pts + count);
    if (closed) path.push_back(pts[0]);
    dl->AddPolyline(path.data(), static_cast<int>(path.size()), IM_COL32(0, 0, 0, 235), 0, 4.0f);
    float const dash   = 7.0f;
    float const gap    = 6.0f;
    float const period = dash + gap;
    // 界面动画关闭时选框虚线静止（offset 固定为 0）
    float const offset = UiTheme::getInstance().animations() ? std::fmod(time * 34.0f, period) : 0.0f;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        ImVec2 const a = path[i];
        ImVec2 const b = path[i + 1];
        float const  dx  = b.x - a.x;
        float const  dy  = b.y - a.y;
        float const  len = std::sqrt(dx * dx + dy * dy);
        if (len < 1.0f) continue;
        float const ux = dx / len, uy = dy / len;
        for (float t = -offset; t < len; t += period) {
            float const s0 = std::max(t, 0.0f);
            float const s1 = std::min(t + dash, len);
            if (s1 <= s0) continue;
            dl->AddLine(
                ImVec2(a.x + ux * s0, a.y + uy * s0),
                ImVec2(a.x + ux * s1, a.y + uy * s1),
                IM_COL32(255, 255, 255, 255),
                2.0f
            );
        }
    }
}

void drawMarchingRect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float time) {
    ImVec2 const pts[4] = {ImVec2(p0.x, p0.y), ImVec2(p1.x, p0.y), ImVec2(p1.x, p1.y), ImVec2(p0.x, p1.y)};
    drawMarchingPath(dl, pts, 4, true, time);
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
    mSelVersion++;
    mHover = HoverInfo{};
    mZoomTarget = mZoom;
    mFollowSnap = true;
    mLastUpdate = {};
    diag::log("MapView: onLeaveWorld");
}

uint64_t MapView::chunkKey(int cx, int cz, int dim) const {
    return (uint64_t(uint32_t(cx)) << 32) | uint32_t(cz) | (uint64_t(dim & 0xFF) << 56);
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

                // 地表相关子区块都未加载（占位符）则本列无数据
                {
                    int  r1 = (hRaw - minY) >> 4;
                    int  r2 = (hRaw - 1 - minY) >> 4;
                    bool p1 = (r1 < 0 || r1 >= subCount || subs[r1].isPlaceHolderSubChunk());
                    bool p2 = (r2 < 0 || r2 >= subCount || subs[r2].isPlaceHolderSubChunk());
                    if (p1 && p2) {
                        fresh.rgba[idx] = 0;
                        continue;
                    }
                }
                // 从高度图所在格往下找第一个可见方块：植物 / 树叶 / 水 / 雪层都算；
                // 玻璃 / 结构空位 / 屏障 / 传送门 是透视方块，继续往下看（与 BedrockMap 一致）
                std::string   tn;
                ChunkBlockPos local{static_cast<uchar>(x), ChunkLocalHeight{0}, static_cast<uchar>(z)};
                int           surfY = hRaw;
                bool          found = false;
                for (int step = 0, y = hRaw; step < 12 && y >= minY; ++step, --y) {
                    ChunkBlockPos const loc(
                        static_cast<uchar>(x),
                        ChunkLocalHeight{static_cast<short>(y - chunk->mMin->y)},
                        static_cast<uchar>(z)
                    );
                    Block const& b  = chunk->getBlock(loc);
                    std::string  nm = b.getTypeName();
                    if (nm == "minecraft:air" || nm == "minecraft:client_request_placeholder_block") continue;
                    // 1.26.51 的 BlockType::mMaterial 是 Material 对象；1.26.60 是 TypedStorage 包装（支持 ->）
                    auto const& bt = b.getBlockType();
                    auto        mt = blockMaterialType(bt);
                    if (mt == MaterialType::Glass || mt == MaterialType::StructureVoid
                        || mt == MaterialType::Barrier || mt == MaterialType::Portal) {
                        continue;
                    }
                    tn    = std::move(nm);
                    local = loc;
                    surfY = y;
                    found = true;
                    break;
                }
                if (!found) {
                    fresh.rgba[idx] = 0;
                    continue;
                }
                if (!sFirstLogged) {
                    dbgMinH = std::min(dbgMinH, hRaw);
                    dbgMaxH = std::max(dbgMaxH, hRaw);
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
        bool const smooth = UiTheme::getInstance().animations() && !mFollowSnap;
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
            int cx = static_cast<int>(it->first >> 32);
            int cz = static_cast<int>(it->first & 0xFFFFFFFFu);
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
    if (UiTheme::getInstance().animations()) {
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
    auto ops = effectiveOps();
    SelRect bbox;
    if (!selOpsBBox(ops, bbox)) {
        mSel = Selection{};
        return;
    }
    bool anySub = false;
    for (auto const& op : ops) {
        if (!op.add) {
            anySub = true;
            break;
        }
    }
    if (anySub) {
        long long const area = static_cast<long long>(bbox.x2 - bbox.x1 + 1) * (bbox.z2 - bbox.z1 + 1);
        if (area <= 200000) {
            bool any = false;
            for (int z = bbox.z1; z <= bbox.z2 && !any; ++z) {
                for (int x = bbox.x1; x <= bbox.x2; ++x) {
                    if (pointInSelOps(ops, x, z)) {
                        any = true;
                        break;
                    }
                }
            }
            if (!any) {
                mSel = Selection{};
                return;
            }
        }
    }
    mSel.valid = true;
    mSel.x1    = bbox.x1;
    mSel.z1    = bbox.z1;
    mSel.x2    = bbox.x2;
    mSel.z2    = bbox.z2;
}

int MapView::selectionBlocks() const {
    if (mSelBlocksCacheVersion == mSelVersion) return mSelBlocksCache;
    auto   ops = effectiveOps();
    SelRect bbox;
    int    result = 0;
    if (!selOpsBBox(ops, bbox)) {
        result = 0;
    } else {
        long long const area = static_cast<long long>(bbox.x2 - bbox.x1 + 1) * (bbox.z2 - bbox.z1 + 1);
        if (area > 2000000) {
            result = -1;
        } else {
            int cnt = 0;
            for (int z = bbox.z1; z <= bbox.z2; ++z) {
                for (int x = bbox.x1; x <= bbox.x2; ++x) {
                    if (pointInSelOps(ops, x, z)) ++cnt;
                }
            }
            result = cnt;
        }
    }
    mSelBlocksCache        = result;
    mSelBlocksCacheVersion = mSelVersion;
    return result;
}

void MapView::setSelection(int x1, int z1, int x2, int z2) {
    mSelOps.clear();
    mSelOps.push_back(makeRectOp(normalizeSelRect(x1, z1, x2, z2), true));
    mDragMode = DragMode::None;
    ++mSelVersion;
    recomputeSelection();
}

void MapView::clearSelection() {
    mSelOps.clear();
    mDragMode = DragMode::None;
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
    ++mSelVersion;
    recomputeSelection();
    diag::log(
        "MapView: selection ops=%zu (+%d/-%d) rect=(%d,%d)-(%d,%d)",
        mSelOps.size(),
        [&] { int n = 0; for (auto const& o : mSelOps) n += o.add ? 1 : 0; return n; }(),
        [&] { int n = 0; for (auto const& o : mSelOps) n += o.add ? 0 : 1; return n; }(),
        mDragRect.x1,
        mDragRect.z1,
        mDragRect.x2,
        mDragRect.z2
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

void MapView::drawCanvas(ImVec2 rectMin, ImVec2 rectMax, bool hovered) {
    mLastRectMin = rectMin;
    mLastRectMax = rectMax;
    mHovered     = hovered;

    // 应用准星方块快照（按钮请求 → 游戏线程采集 → 这里生效）
    applyCrosshairSnapshot();

    // 平滑缩放：界面动画开启时以鼠标为锚点逐帧 lerp 到目标缩放；关闭时立即到位
    {
        bool const anim = UiTheme::getInstance().animations();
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

    // 左键拖拽平移地图（左键被 InvisibleButton 捕获，不会拖动窗口）
    if (mHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) mPanning = true;
    if (mPanning) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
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

    // 右键操作（PS 风格矩形选框）：点选方块 / 双击选整区块 / Ctrl+右键多点 / 拖动框选（新建/加选/减选）
    {
        auto const& io   = ImGui::GetIO();
        bool const  down = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        auto        modeToDrag = [](SelMode m) {
            return m == SelMode::Add ? DragMode::Add : (m == SelMode::Subtract ? DragMode::Subtract : DragMode::Replace);
        };

        if (!down) {
            // 松手：结束本次右键交互
            if (mDragMode != DragMode::None) {
                commitDrag();
            } else if (mDragPending && !mRightSuppress) {
                pickBlockAt(mwx, mwz); // 未拖动 → 点击选方块
            }
            mDragPending   = false;
            mRightSuppress = false;
            mRightDown     = false;
        } else if (mHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            // 刚按下
            mRightDown     = true;
            mRightDownPos  = mouse;
            mDragPending   = false;
            mRightSuppress = false;
            if (io.KeyCtrl) {
                // Ctrl+右键：多点选择（HSA 批量刷新点）
                toggleMultiAt(mwx, mwz);
                mRightSuppress = true;
            } else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Right)) {
                // 双击右键：快速选中整个区块
                pickBlockAt(mwx, mwz);
                selectChunkAt(mwx, mwz);
                mRightSuppress = true;
            } else {
                mDragPending = true;
                mDragX0      = mwx;
                mDragZ0      = mwz;
                mDragRect    = normalizeSelRect(mwx, mwz, mwx, mwz);
            }
        } else if (mRightDown && !mRightSuppress) {
            // 按住：移动超过 4px → 开始拖动框选
            if (mDragPending) {
                float const dx = mouse.x - mRightDownPos.x;
                float const dy = mouse.y - mRightDownPos.y;
                if (dx * dx + dy * dy > 16.0f) {
                    mDragPending = false;
                    mDragOp      = io.KeyShift ? DragMode::Add : (io.KeyAlt ? DragMode::Subtract : modeToDrag(mSelMode));
                    mDragMode    = mDragOp;
                    ++mSelVersion;
                    recomputeSelection();
                }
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

    // 选区：松手后只显示最终选区框（PS 风格黑白流动虚线，加粗）；拖动中显示彩色预览
    float const nowTime = static_cast<float>(ImGui::GetTime());
    auto        drawCommittedSelection = [&]() {
        SelRect bb;
        if (!mSelOps.empty() && selOpsBBox(mSelOps, bb)) {
            ImVec2 p0 = project(static_cast<float>(bb.x1), static_cast<float>(bb.z1), center, zoom);
            ImVec2 p1 = project(static_cast<float>(bb.x2 + 1), static_cast<float>(bb.z2 + 1), center, zoom);
            dl->AddRectFilled(p0, p1, IM_COL32(255, 255, 255, 14));
            drawMarchingRect(dl, p0, p1, nowTime);
        }
    };
    if (mDragMode == DragMode::None) {
        drawCommittedSelection();
    } else {
        // 拖拽中：加选 / 减选时保留已提交选区（流动虚线），替换时只显示预览
        if (mDragOp != DragMode::Replace) drawCommittedSelection();
        // 正在拖拽的预览：蓝色 = 新建 / 加选，红色 = 减选
        ImVec2 p0 = project(static_cast<float>(mDragRect.x1), static_cast<float>(mDragRect.z1), center, zoom);
        ImVec2 p1 = project(static_cast<float>(mDragRect.x2 + 1), static_cast<float>(mDragRect.z2 + 1), center, zoom);
        if (mDragOp == DragMode::Subtract) {
            dl->AddRectFilled(p0, p1, IM_COL32(255, 80, 80, 90));
            dl->AddRect(p0, p1, IM_COL32(255, 130, 130, 255), 0.0f, 0, 2.5f);
        } else {
            dl->AddRectFilled(p0, p1, IM_COL32(90, 160, 255, 80));
            dl->AddRect(p0, p1, IM_COL32(160, 210, 255, 255), 0.0f, 0, 2.5f);
        }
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

    // 悬停信息条（左下角）
    {
        dl->PopClipRect();
        char buf[320];
        if (mHover.valid) {
            std::string const bname = ops::biomeName(mHover.biomeId);
            std::snprintf(
                buf,
                sizeof(buf),
                "(%d, %d, %d)   群系: %s (%d)   方块: %s",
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

    handleWheel();
}

} // namespace bedieditor
