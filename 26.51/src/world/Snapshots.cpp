#include "world/Snapshots.h"

#include "diag/Log.h"
#include "world/WorldData.h"

#include <ll/api/service/Bedrock.h>

#include <mc/deps/core/math/Vec3.h>
#include <mc/deps/ecs/gamerefs_entity/EntityContext.h>
#include <mc/deps/ecs/gamerefs_entity/GameRefsEntity.h>
#include <mc/deps/nbt/CompoundTag.h>
#include <mc/legacy/ActorRuntimeID.h>
#include <mc/world/actor/Actor.h>
#include <mc/world/actor/player/Player.h>
#include <mc/world/actor/player/PlayerListEntry.h>
#include <mc/world/item/SaveContext.h>
#include <mc/world/level/BlockPos.h>
#include <mc/world/level/BlockSource.h>
#include <mc/world/level/ChunkBlockPos.h>
#include <mc/world/level/ChunkLocalHeight.h>
#include <mc/world/level/Level.h>
#include <mc/world/level/biome/Biome.h>
#include <mc/world/level/block/Block.h>
#include <mc/world/level/block/actor/BlockActor.h>
#include <mc/world/level/chunk/LevelChunk.h>
#include <mc/world/level/dimension/Dimension.h>
#include <mc/world/phys/HitResult.h>
#include <mc/world/phys/HitResultType.h>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace bedieditor::snap {

namespace {

constexpr float kEntityRadius = 64.0f;

std::mutex gMutex;

// 方块快照由两部分拼成：客户端线程（方块名/群系） + 服务端线程（方块实体 NBT）
struct BlockBuild {
    bool        pendingClient = false;
    bool        pendingServer = false;
    bool        clientDone    = false;
    bool        serverDone    = false;
    int         x = 0, y = 0, z = 0;
    bool        valid = false;
    std::string name;
    std::string biome;
    bool        hasBe = false;
    std::string nbt;
};

struct State {
    BlockInfo block;
    BlockBuild build;
    int       reqX = 0, reqY = 0, reqZ = 0;

    std::vector<EntityInfo> entities;
    bool                    pendingEntityList = false;

    EntityNbtInfo entityNbt;
    bool          pendingEntityNbt = false;
    uint64_t      reqEntityId      = 0;

    LocalPlayerInfo localPlayer;
    bool            pendingLocalPlayer = false;
    bool            singlePlayer       = false;

    CrosshairInfo crosshair;
    bool          pendingCrosshair = false;
    uint64_t      crosshairGen     = 0;

    uint64_t blockGen     = 0;
    uint64_t entityNbtGen = 0;
};

State g;

// 两半都到齐才提交（保证 UI 拿到完整快照同时 generation 只递增一次）；调用时须持锁
bool tryCommitLocked() {
    if (!g.build.clientDone || !g.build.serverDone) return false;
    BlockInfo info;
    info.valid          = g.build.valid;
    info.x              = g.build.x;
    info.y              = g.build.y;
    info.z              = g.build.z;
    info.blockName      = g.build.name;
    info.biomeName      = g.build.biome;
    info.hasBlockEntity = g.build.hasBe;
    info.nbt            = g.build.nbt;
    info.generation     = ++g.blockGen;
    g.block             = std::move(info);
    g.build.clientDone  = false;
    g.build.serverDone  = false;
    return true;
}

// 找服务端侧本地玩家实体：优先玩家列表（服务端线程安全），再兜底遍历实体
Player* findLocalServerPlayer() {
    auto level = ll::service::getLevel();
    if (!level) return nullptr;
    for (auto const& kv : level->getPlayerList()) {
        if (Player* p = level->getPlayer(kv.second.mId.get())) return p;
    }
    for (auto const& owner : level->getEntities()) {
        auto r = owner.tryUnwrap<Actor>();
        if (r && r->isPlayer()) return static_cast<Player*>(&*r);
    }
    return nullptr;
}

} // namespace

void requestBlock(int x, int y, int z) {
    std::lock_guard<std::mutex> lock(gMutex);
    g.reqX                 = x;
    g.reqY                 = y;
    g.reqZ                 = z;
    g.build.pendingClient  = true;
    g.build.pendingServer  = true;
    g.build.clientDone     = false;
    g.build.serverDone     = false;
    g.build.x              = x;
    g.build.y              = y;
    g.build.z              = z;
}

void requestEntityList() {
    std::lock_guard<std::mutex> lock(gMutex);
    g.pendingEntityList = true;
}

void requestEntityNbt(uint64_t runtimeId) {
    std::lock_guard<std::mutex> lock(gMutex);
    g.pendingEntityNbt = true;
    g.reqEntityId      = runtimeId;
}

void requestLocalPlayer() {
    std::lock_guard<std::mutex> lock(gMutex);
    g.pendingLocalPlayer = true;
}

void requestCrosshair() {
    std::lock_guard<std::mutex> lock(gMutex);
    g.pendingCrosshair = true;
}

BlockInfo block() {
    std::lock_guard<std::mutex> lock(gMutex);
    return g.block;
}

std::vector<EntityInfo> entities() {
    std::lock_guard<std::mutex> lock(gMutex);
    return g.entities;
}

EntityNbtInfo entityNbt() {
    std::lock_guard<std::mutex> lock(gMutex);
    return g.entityNbt;
}

LocalPlayerInfo localPlayer() {
    std::lock_guard<std::mutex> lock(gMutex);
    return g.localPlayer;
}

CrosshairInfo crosshair() {
    std::lock_guard<std::mutex> lock(gMutex);
    return g.crosshair;
}

bool singlePlayer() {
    std::lock_guard<std::mutex> lock(gMutex);
    return g.singlePlayer;
}

// ---------------------------------------------------------------------------
// 客户端线程：读取客户端侧数据（方块名/群系、准星命中）
// ---------------------------------------------------------------------------
void sync() {
    auto& w = world();
    if (!w.inWorld) return;

    bool doBlock = false;
    int  bx = 0, by = 0, bz = 0;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (g.build.pendingClient) {
            g.build.pendingClient = false;
            doBlock               = true;
            bx                    = g.reqX;
            by                    = g.reqY;
            bz                    = g.reqZ;
        }
    }
    if (doBlock) {
        bool        valid = false;
        std::string name, biome;
        BlockSource* region = currentRegion();
        if (region) {
            BlockPos     pos(bx, by, bz);
            Block const& blk = region->getBlock(pos);
            name             = blk.getTypeName();
            if (LevelChunk* chunk = getLoadedChunk(*region, bx >> 4, bz >> 4)) {
                ChunkBlockPos local(
                    static_cast<uchar>(bx & 15),
                    ChunkLocalHeight{0},
                    static_cast<uchar>(bz & 15)
                );
                biome = chunk->getBiome(local).mHash->getString();
            }
            valid = true;
        }
        bool commit = false;
        {
            std::lock_guard<std::mutex> lock(gMutex);
            if (g.reqX == bx && g.reqY == by && g.reqZ == bz) {
                g.build.x          = bx;
                g.build.y          = by;
                g.build.z          = bz;
                g.build.valid      = g.build.valid || valid;
                g.build.name       = std::move(name);
                g.build.biome      = std::move(biome);
                g.build.clientDone = true;
                commit             = tryCommitLocked();
            }
        }
        if (commit) {
            BlockInfo info = block();
            diag::log(
                "Snapshots: block @(%d,%d,%d) valid=%d be=%d len=%zu",
                info.x,
                info.y,
                info.z,
                info.valid ? 1 : 0,
                info.hasBlockEntity ? 1 : 0,
                info.nbt.size()
            );
        }
    }

    bool doCrosshair = false;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (g.pendingCrosshair) {
            g.pendingCrosshair = false;
            doCrosshair        = true;
        }
    }
    if (doCrosshair) {
        CrosshairInfo info;
        if (w.client) {
            HitResult const& hit = w.client->getLatestHitResult();
            if (hit.mType == HitResultType::Tile) {
                info.valid = true;
                info.x     = hit.mBlock.x;
                info.y     = hit.mBlock.y;
                info.z     = hit.mBlock.z;
            }
        }
        {
            std::lock_guard<std::mutex> lock(gMutex);
            info.generation = ++g.crosshairGen;
            g.crosshair     = info;
        }
        diag::log("Snapshots: crosshair valid=%d (%d,%d,%d)", info.valid ? 1 : 0, info.x, info.y, info.z);
    }
}

// ---------------------------------------------------------------------------
// 服务端线程（ServerLevelTickEvent）：读服务端数据（方块实体 NBT、实体、玩家）
// ---------------------------------------------------------------------------
void syncServer() {
    auto& w = world();
    if (!w.inWorld) return;

    {
        bool sp = ll::service::getLevel().has_value();
        std::lock_guard<std::mutex> lock(gMutex);
        g.singlePlayer = sp;
    }

    // ---- 方块实体 NBT ----
    bool doBlock = false;
    int  bx = 0, by = 0, bz = 0;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (g.build.pendingServer) {
            g.build.pendingServer = false;
            doBlock               = true;
            bx                    = g.reqX;
            by                    = g.reqY;
            bz                    = g.reqZ;
        }
    }
    if (doBlock) {
        bool        valid = false;
        bool        hasBe = false;
        std::string nbt;
        BlockSource* region = currentServerRegion();
        if (region) {
            valid          = true;
            BlockPos pos(bx, by, bz);
            if (BlockActor* be = region->getBlockEntity(pos)) {
                hasBe = true;
                CompoundTag tag;
                SaveContext saveCtx{SaveContext::SaveUseCase::SaveToDisk};
                be->save(tag, saveCtx);
                nbt = tag.toSnbt(SnbtFormat::Jsonify);
            }
        }
        bool commit = false;
        {
            std::lock_guard<std::mutex> lock(gMutex);
            if (g.reqX == bx && g.reqY == by && g.reqZ == bz) {
                g.build.x          = bx;
                g.build.y          = by;
                g.build.z          = bz;
                g.build.valid      = g.build.valid || valid;
                g.build.hasBe      = hasBe;
                g.build.nbt        = std::move(nbt);
                g.build.serverDone = true;
                commit             = tryCommitLocked();
            }
        }
        if (commit) {
            BlockInfo info = block();
            diag::log(
                "Snapshots: block @(%d,%d,%d) valid=%d be=%d len=%zu",
                info.x,
                info.y,
                info.z,
                info.valid ? 1 : 0,
                info.hasBlockEntity ? 1 : 0,
                info.nbt.size()
            );
        }
    }

    // ---- 实体列表 ----
    bool doList = false;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (g.pendingEntityList) {
            g.pendingEntityList = false;
            doList              = true;
        }
    }
    if (doList) {
        std::vector<EntityInfo> list;
        auto                    level = ll::service::getLevel();
        if (level) {
            for (auto const& owner : level->getEntities()) {
                auto actorRef = owner.tryUnwrap<Actor>();
                if (!actorRef) continue;
                Actor& actor = *actorRef;

                auto const& pos  = actor.getPosition();
                float       dx   = pos.x - w.playerX;
                float       dy   = pos.y - w.playerY;
                float       dz   = pos.z - w.playerZ;
                float       dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist > kEntityRadius) continue;

                EntityInfo e;
                e.runtimeId = actor.getRuntimeID().rawID;
                e.typeName  = actor.getTypeName();
                e.nameTag   = actor.getNameTag();
                e.x         = pos.x;
                e.y         = pos.y;
                e.z         = pos.z;
                e.dist      = dist;
                e.isPlayer  = actor.isPlayer();
                list.push_back(std::move(e));
            }

            // 本地玩家（Level::getEntities() 可能不含玩家，单独补上）
            if (Player* sp = findLocalServerPlayer()) {
                uint64_t rid   = sp->getRuntimeID().rawID;
                bool     found = false;
                for (auto const& e : list) {
                    if (e.runtimeId == rid) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    auto const& pos  = sp->getPosition();
                    float       dx   = pos.x - w.playerX;
                    float       dy   = pos.y - w.playerY;
                    float       dz   = pos.z - w.playerZ;
                    EntityInfo  e;
                    e.runtimeId = rid;
                    e.typeName  = sp->getTypeName();
                    e.nameTag   = sp->getRealName();
                    e.x         = pos.x;
                    e.y         = pos.y;
                    e.z         = pos.z;
                    e.dist      = std::sqrt(dx * dx + dy * dy + dz * dz);
                    e.isPlayer  = true;
                    list.push_back(std::move(e));
                }
            }

            std::sort(list.begin(), list.end(), [](EntityInfo const& a, EntityInfo const& b) {
                if (a.isPlayer != b.isPlayer) return a.isPlayer;
                return a.dist < b.dist;
            });
        }
        std::lock_guard<std::mutex> lock(gMutex);
        g.entities = std::move(list);
    }

    // ---- 实体 NBT ----
    bool     doEntityNbt = false;
    uint64_t reqEntityId = 0;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (g.pendingEntityNbt) {
            g.pendingEntityNbt = false;
            doEntityNbt        = true;
            reqEntityId        = g.reqEntityId;
        }
    }
    if (doEntityNbt) {
        EntityNbtInfo info;
        info.runtimeId = reqEntityId;
        auto level     = ll::service::getLevel();
        if (level && reqEntityId != 0) {
            Actor* a = level->getRuntimeEntity(ActorRuntimeID(reqEntityId), false);
            if (a) {
                CompoundTag tag;
                if (a->save(tag)) {
                    info.valid = true;
                    info.nbt   = tag.toSnbt(SnbtFormat::Jsonify);
                }
            }
        }
        {
            std::lock_guard<std::mutex> lock(gMutex);
            info.generation = ++g.entityNbtGen;
            g.entityNbt     = std::move(info);
        }
        diag::log(
            "Snapshots: entity nbt id=%llu valid=%d",
            (unsigned long long)reqEntityId,
            info.valid ? 1 : 0
        );
    }

    // ---- 本地玩家 ----
    bool doLocal = false;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (g.pendingLocalPlayer) {
            g.pendingLocalPlayer = false;
            doLocal              = true;
        }
    }
    if (doLocal) {
        LocalPlayerInfo info;
        if (Player* sp = findLocalServerPlayer()) {
            auto const& p  = sp->getPosition();
            info.valid     = true;
            info.runtimeId = sp->getRuntimeID().rawID;
            info.name      = sp->getRealName();
            info.x         = p.x;
            info.y         = p.y;
            info.z         = p.z;
            info.dim       = static_cast<int>(sp->getDimensionId());
            info.health    = static_cast<float>(sp->getHealth());
        }
        {
            std::lock_guard<std::mutex> lock(gMutex);
            g.localPlayer = std::move(info);
        }
    }
}

} // namespace bedieditor::snap
