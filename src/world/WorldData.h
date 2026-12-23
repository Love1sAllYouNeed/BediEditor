#pragma once

#include <mc/client/game/ClientInstance.h>
#include <mc/client/player/LocalPlayer.h>
#include <mc/deps/core/math/Color.h>
#include <mc/world/level/BlockPos.h>
#include <mc/world/level/BlockSource.h>
#include <mc/world/level/ChunkBlockPos.h>
#include <mc/world/level/ChunkLocalHeight.h>
#include <mc/world/level/block/Block.h>
#include <mc/world/level/block/BlockType.h>
#include <mc/world/level/block/TintMethod.h>
#include <mc/world/level/block/components/BlockMapColorComponent.h>
#include <mc/world/level/biome/Biome.h>
#include <mc/world/level/biome/biome_color_sampling/BiomeColorSampling.h>
#include <mc/world/level/biome/biome_color_sampling/MapPolicy.h>
#include <mc/world/level/chunk/ChunkState.h>
#include <mc/world/level/chunk/LevelChunk.h>
#include <mc/world/level/material/Material.h>

#include <cstdint>

namespace bedieditor {

// 当前世界快照（由 PlayerHook 维护；不缓存游戏指针，每帧现取）
struct WorldState {
    ClientInstance* client  = nullptr;
    int             dimId   = 0;
    float           playerX = 0.0f;
    float           playerY = 0.0f;
    float           playerZ = 0.0f;
    bool            inWorld = false;
};

WorldState& world();

// 每帧现取的客户端区块源（世界指针可能随时失效，绝不跨帧持有）
BlockSource* currentRegion();

// 单人世界内嵌服务端的区块源（编辑与 NBT 读数用它；多人联机返回 nullptr）
BlockSource* currentServerRegion();

// 已加载的区块（未加载返回 nullptr）
LevelChunk* getLoadedChunk(BlockSource& region, int cx, int cz);

// 列地表高度（世界 Y 坐标）
int surfaceHeight(LevelChunk* chunk, int x, int z);

// 方块的地图色（含群系染色），与游戏内地图一致
// 地图地表色：贴图平均色 × 群系染色（BedrockMap / Lamium 方案）；贴图缺失时回退到游戏制图地图色。
// pending=true 表示本帧贴图加载预算用完（该区块需稍后重扫）。
mce::Color mapColorOf(Block const& block, BlockSource& source, BlockPos const& pos, bool& pending);

// mce::Color → 打包 RGBA（0xRRGGBBAA）
uint32_t packColor(mce::Color const& c);

} // namespace bedieditor
