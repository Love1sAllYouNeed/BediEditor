#include "world/EditQueue.h"

#include "diag/Log.h"
#include "world/WorldData.h"

#include <ll/api/service/Bedrock.h>

#include <mc/dataloadhelper/DefaultDataLoadHelper.h>
#include <mc/deps/core/string/HashedString.h>
#include <mc/deps/nbt/CompoundTag.h>
#include <mc/legacy/ActorRuntimeID.h>
#include <mc/world/actor/Actor.h>
#include <mc/world/item/SaveContextFactory.h>
#include <mc/world/level/Level.h>
#include <mc/world/level/block/Block.h>
#include <mc/world/level/block/BlockChangeContext.h>
#include <mc/world/level/block/actor/BlockActor.h>
#include <mc/world/level/dimension/Dimension.h>

#include <deque>
#include <mutex>

namespace bedieditor::edit {

namespace {
std::deque<Request> s_queue;
std::mutex          s_mutex;
std::string         s_lastResult;
bool                s_hasResult = false;
} // namespace

void submit(Request&& req) {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_queue.push_back(std::move(req));
}

void process() {
    Request r;
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (s_queue.empty()) return;
            r = std::move(s_queue.front());
            s_queue.pop_front();
        }

        auto level = ll::service::getLevel();
        if (!level) {
            s_lastResult = "失败：单人服务端不可用";
            s_hasResult  = true;
            diag::log("EditQueue: no server level");
            continue;
        }

        auto dimRef = level->getDimension((DimensionType)r.dim);
        auto dim    = dimRef.lock();
        if (!dim) {
            s_lastResult = "失败：维度不可用";
            s_hasResult  = true;
            continue;
        }

        switch (r.kind) {
        case Request::Kind::SetBlock: {
            auto block = Block::tryGetFromRegistry(HashedString(r.text));
            if (!block) {
                s_lastResult = "失败：未知方块名 " + r.text;
                s_hasResult  = true;
                diag::log("EditQueue: unknown block %s", r.text.c_str());
                break;
            }
            BlockChangeContext ctx{};
            bool ok = dim->getBlockSourceFromMainChunkSource().setBlock(r.pos, *block, 3, nullptr, ctx);
            s_lastResult = ok ? ("已写入方块 " + r.text) : "失败：setBlock 返回 false";
            s_hasResult  = true;
            diag::log("EditQueue: setBlock %s @(%d,%d,%d) -> %d", r.text.c_str(), r.pos.x, r.pos.y, r.pos.z, ok);
            break;
        }
        case Request::Kind::LoadNbt: {
            auto edited = CompoundTag::fromSnbt(r.text);
            if (!edited) {
                s_lastResult = "失败：SNBT 解析失败";
                s_hasResult  = true;
                break;
            }
            BlockActor* be = dim->getBlockSourceFromMainChunkSource().getBlockEntity(r.pos);
            if (!be) {
                s_lastResult = "失败：目标没有方块实体";
                s_hasResult  = true;
                break;
            }
            DefaultDataLoadHelper helper{};
            be->load(*level, *edited, helper);

            // 写后回读校验：确认 load 真的生效（用 SaveToDisk 上下文，与展示/落盘一致）
            CompoundTag after;
            SaveContext saveCtx{SaveContext::SaveUseCase::SaveToDisk};
            be->save(after, saveCtx);
            bool same = (after.toSnbt(SnbtFormat::Jsonify) == edited->toSnbt(SnbtFormat::Jsonify));
            s_lastResult = same ? "已写入 NBT" : "已写入 NBT（回读不一致，可能字段被游戏改写）";
            s_hasResult  = true;
            diag::log(
                "EditQueue: load NBT @(%d,%d,%d) readbackEqual=%d outLen=%zu",
                r.pos.x,
                r.pos.y,
                r.pos.z,
                same ? 1 : 0,
                after.toSnbt(SnbtFormat::Minimize).size()
            );
            break;
        }
        case Request::Kind::LoadEntityNbt: {
            Actor* a = level->getRuntimeEntity(ActorRuntimeID(r.entityId), false);
            if (!a) {
                s_lastResult = "失败：实体不存在";
                s_hasResult  = true;
                break;
            }
            auto edited = CompoundTag::fromSnbt(r.text);
            if (!edited) {
                s_lastResult = "失败：SNBT 解析失败";
                s_hasResult  = true;
                break;
            }
            DefaultDataLoadHelper helper{};
            bool ok = a->load(*edited, helper);
            CompoundTag after;
            a->save(after);
            bool same = (after.toSnbt(SnbtFormat::Jsonify) == edited->toSnbt(SnbtFormat::Jsonify));
            if (!ok) {
                s_lastResult = "失败：实体 load 返回 false";
            } else if (same) {
                s_lastResult = "已写入实体 NBT";
            } else {
                s_lastResult = "已写入实体 NBT（回读不一致，可能字段被游戏改写）";
            }
            s_hasResult = true;
            diag::log(
                "EditQueue: load entity NBT id=%llu ok=%d readbackEqual=%d",
                (unsigned long long)r.entityId,
                ok ? 1 : 0,
                same ? 1 : 0
            );
            break;
        }
        case Request::Kind::TeleportEntity: {
            Actor* a = level->getRuntimeEntity(ActorRuntimeID(r.entityId), false);
            if (!a) {
                s_lastResult = "失败：实体不存在";
                s_hasResult  = true;
                break;
            }
            a->teleport(r.target, (DimensionType)r.targetDim);
            s_lastResult = "已传送实体";
            s_hasResult  = true;
            diag::log("EditQueue: teleport entity %llu", (unsigned long long)r.entityId);
            break;
        }
        case Request::Kind::RemoveEntity: {
            Actor* a = level->getRuntimeEntity(ActorRuntimeID(r.entityId), false);
            if (!a) {
                s_lastResult = "失败：实体不存在";
                s_hasResult  = true;
                break;
            }
            a->remove();
            s_lastResult = "已移除实体";
            s_hasResult  = true;
            diag::log("EditQueue: remove entity %llu", (unsigned long long)r.entityId);
            break;
        }
        }
    }
}

std::string lastResult() {
    if (s_hasResult) {
        return s_lastResult;
    }
    return {};
}

} // namespace bedieditor::edit
