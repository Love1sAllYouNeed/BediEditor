#include "world/WorldData.h"

#include "diag/Log.h"
#include "world/BlockTex.h"

#include <ll/api/service/Bedrock.h>

#include <mc/client/world/level/biome/biome_color_sampling/TessellationPolicy.h>
#include <mc/world/level/Level.h>
#include <mc/world/level/dimension/Dimension.h>

#include <algorithm>
#include <cmath>

namespace bedieditor {

WorldState& world() {
    static WorldState state;
    return state;
}

BlockSource* currentRegion() {
    auto& w = world();
    if (!w.inWorld || !w.client) return nullptr;
    LocalPlayer* player = w.client->getLocalPlayer();
    return player ? &player->getDimensionBlockSource() : nullptr;
}

BlockSource* currentServerRegion() {
    auto& w = world();
    if (!w.inWorld) return nullptr;
    auto level = ll::service::getLevel();
    if (!level) return nullptr;
    auto dimRef = level->getDimension((DimensionType)w.dimId);
    auto dim    = dimRef.lock();
    if (!dim) return nullptr;
    return &dim->getBlockSourceFromMainChunkSource();
}

LevelChunk* getLoadedChunk(BlockSource& region, int cx, int cz) {
    LevelChunk* chunk = region.getChunk(cx, cz);
    return (chunk && chunk->mLoadState.get() == ChunkState::Loaded) ? chunk : nullptr;
}

int surfaceHeight(LevelChunk* chunk, int x, int z) {
    // minY 从区块源现取，避免跨帧缓存游戏状态
    int minY = chunk->mMin->y;
    return chunk->mHeightmap.get()[z * 16 + x].mVal + minY;
}

namespace {
bool usableColor(mce::Color const& c) {
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && (c.r + c.g + c.b) > 0.03f;
}

mce::Color colorFromArgb(int argb) {
    auto part = [argb](int shift) { return static_cast<float>((argb >> shift) & 0xFF) / 255.0f; };
    return mce::Color(part(16), part(8), part(0), 1.0f);
}

// 用制图地图的群系采样（getMapGrassColor 等，绝不会返回黑色）取群系染色
bool sampleMapTint(TintMethod tint, Biome const& biome, BlockPos const& pos, mce::Color& out) {
    int sample = 0;
    switch (tint) {
    case TintMethod::Grass:
        sample = BiomeColorSampling::getMapGrassColor(biome, pos);
        break;
    case TintMethod::DefaultFoliage:
        sample = BiomeColorSampling::getMapDefaultFoliageColor(biome, pos);
        break;
    case TintMethod::BirchFoliage:
        sample = BiomeColorSampling::getMapBirchFoliageColor(biome, pos);
        break;
    case TintMethod::EvergreenFoliage:
        sample = BiomeColorSampling::getMapEvergreenFoliageColor(biome, pos);
        break;
    case TintMethod::DryFoliage:
        sample = BiomeColorSampling::getMapDryFoliageColor(biome, pos);
        break;
    case TintMethod::Water:
        sample = BiomeColorSampling::getWaterColor(biome, pos);
        break;
    default:
        return false;
    }
    out = colorFromArgb(sample);
    return usableColor(out);
}
} // namespace

mce::Color mapColorOf(Block const& block, BlockSource& source, BlockPos const& pos, bool& pending) {
    pending = false;
    auto const&      bt = block.getBlockType();
    TintMethod const tm = bt.mTintMethod;

    // 群系染色（按需算一次）：优先渲染器 tessellation tint（还原世界里的草/叶/水色），
    // 它未就绪返回全黑/NaN 时回退到制图群系采样（getMapGrassColor 等，绝不会黑）。
    bool       tintReady = false;
    bool       hasTint   = false;
    mce::Color  tint(1.0f, 1.0f, 1.0f, 1.0f);
    auto        ensureTint = [&]() {
        if (tintReady) return;
        tintReady = true;
        if (tm == TintMethod::None || tm == TintMethod::RedStoneWire || tm >= TintMethod::Size) return;
        mce::Color t = BiomeColorSampling::getTessellationPolicy(tm).get(block, source, pos, nullptr);
        if (usableColor(t)) {
            tint    = t;
            hasTint = true;
            return;
        }
        if (sampleMapTint(tm, source.getBiome(pos), pos, tint)) hasTint = true;
    };

    char const* kind = "texture";
    mce::Color  out(0.42f, 0.44f, 0.47f, 1.0f);

    // 1) 贴图平均色 × 群系染色（BedrockMap / Lamium 小地图方案）
    auto const tc = tex::blockTopColor(block);
    if (tc.status == tex::Status::Pending) {
        pending = true;
        return out;
    }
    if (tc.status == tex::Status::Ok) {
        ensureTint();
        out = tc.color;
        if (hasTint) {
            out  = mce::Color(out.r * tint.r, out.g * tint.g, out.b * tint.b, 1.0f);
            kind = "texture*tint";
        }
    } else {
        // 2) 回退：游戏制图地图色（getMapColor → raw×tint → tint → raw → 中性灰）
        mce::Color raw = bt.mMapColor.get();
        mce::Color gm  = bt.getMapColor(source, pos, block);
        mce::Color c   = gm;
        if (!(c.a > 0.0f)) c.a = 1.0f;
        kind = "getMapColor";
        if (!usableColor(c)) {
            ensureTint();
            if (usableColor(raw) && hasTint) {
                c    = mce::Color(raw.r * tint.r, raw.g * tint.g, raw.b * tint.b, 1.0f);
                kind = "raw*tint";
            } else if (hasTint) {
                c    = tint;
                kind = "tint";
            } else if (usableColor(raw)) {
                c    = raw;
                kind = "raw";
            } else {
                c    = mce::Color(0.42f, 0.44f, 0.47f, 1.0f);
                kind = "gray";
            }
        }
        out = c;
    }
    out.a = 1.0f;

    // 诊断：前 12 次调用打印原始值，便于核对地图配色
    static int sDbg = 0;
    if (sDbg < 12) {
        ++sDbg;
        diag::log(
            "MapColor dbg #%d: block=%s tintMethod=%d tex=%s tint=(%.2f,%.2f,%.2f) kind=%s final=(%.2f,%.2f,%.2f)",
            sDbg,
            block.getTypeName().c_str(),
            static_cast<int>(tm),
            tc.status == tex::Status::Ok      ? "ok"
            : tc.status == tex::Status::Pending ? "pending"
                                                : "missing",
            tint.r,
            tint.g,
            tint.b,
            kind,
            out.r,
            out.g,
            out.b
        );
    }
    return out;
}

uint32_t packColor(mce::Color const& c) {
    // ImGui ImU32 字节序：R 在最低字节（IM_COL32(R,G,B,A) = R | G<<8 | B<<16 | A<<24）
    auto channel = [](float v) {
        return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return uint32_t(channel(c.r)) | (uint32_t(channel(c.g)) << 8) | (uint32_t(channel(c.b)) << 16)
         | (uint32_t(channel(c.a)) << 24);
}

} // namespace bedieditor
