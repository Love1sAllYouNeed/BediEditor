#include "world/ChunkOps.h"

#include "diag/Log.h"
#include "world/WorldData.h"

#include <ll/api/mod/NativeMod.h>
#include <ll/api/service/Bedrock.h>

#include <mc/dataloadhelper/DefaultDataLoadHelper.h>
#include <mc/deps/ecs/gamerefs_entity/EntityContext.h>
#include <mc/deps/ecs/gamerefs_entity/GameRefsEntity.h>
#include <mc/deps/nbt/CompoundTag.h>
#include <mc/deps/nbt/ListTag.h>
#include <mc/world/actor/Actor.h>
#include <mc/world/item/SaveContext.h>
#include <mc/world/level/BlockPos.h>
#include <mc/world/level/BlockSource.h>
#include <mc/world/level/ChunkBlockPos.h>
#include <mc/world/level/ChunkLocalHeight.h>
#include <mc/world/level/Level.h>
#include <mc/world/level/biome/Biome.h>
#include <mc/world/level/biome/biome_color_sampling/BiomeColorSampling.h>
#include <mc/world/level/biome/registry/BiomeRegistry.h>
#include <mc/world/level/block/Block.h>
#include <mc/world/level/block/BlockChangeContext.h>
#include <mc/world/level/block/BlockType.h>
#include <mc/world/level/block/actor/BlockActor.h>
#include <mc/world/level/block/states/BlockState.h>
#include <mc/world/level/block/states/BlockStateInstance.h>
#include <mc/world/level/chunk/ChunkSource.h>
#include <mc/world/level/chunk/LevelChunk.h>
#include <mc/world/level/chunk/LevelChunkVolumeData.h>
#include <mc/world/level/chunk/SubChunk.h>
#include <mc/world/level/levelgen/structure/BoundingBox.h>
#include <mc/world/level/levelgen/v1/HardcodedSpawnAreaType.h>
#include <mc/world/level/storage/DBStorage.h>
#include <mc/world/level/storage/db_helpers/Category.h>
#include <mc/util/IDataOutput.h>

#include <algorithm>
#include <array>
#include <set>
#include <tuple>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#include <utility>

#include <thread>





namespace bedieditor::ops {

namespace {

namespace fs = std::filesystem;
using Clock  = std::chrono::steady_clock;

constexpr size_t kMaxVolumeCells = 400000; // 结构/区块单次处理上限（约 74³）
constexpr auto   kTickBudget     = std::chrono::milliseconds(3);

// ---------------------------------------------------------------------------
// 路径 / 文件工具
// ---------------------------------------------------------------------------

fs::path modDir() {
    auto mod = ll::mod::NativeMod::current();
    return mod ? mod->getModDir() : fs::current_path();
}
fs::path structuresDir() { return modDir() / "structures"; }
fs::path chunksDir() { return modDir() / "chunks"; }

fs::path utf8Path(std::string const& s) {
    return fs::path(std::u8string(reinterpret_cast<char8_t const*>(s.data()), s.size()));
}

std::string sanitizeName(std::string const& in) {
    std::string out;
    for (char c : in) {
        unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?'
            || c == '*') {
            out.push_back('_');
        } else {
            out.push_back(c);
        }
    }
    size_t a = 0, b = out.size();
    while (a < b && (out[a] == ' ' || out[a] == '.')) ++a;
    while (b > a && (out[b - 1] == ' ' || out[b - 1] == '.')) --b;
    out = out.substr(a, b - a);
    if (out.size() > 80) out.resize(80);
    if (out.empty()) out = "unnamed";
    std::string low;
    for (char c : out) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (low == "con" || low == "prn" || low == "aux" || low == "nul"
        || (low.size() == 4 && (low.rfind("com", 0) == 0 || low.rfind("lpt", 0) == 0)
            && std::isdigit(static_cast<unsigned char>(low[3])))) {
        out = "_" + out;
    }
    return out;
}

std::string nowStamp() {
    std::time_t t = std::time(nullptr);
    std::tm     tm{};
    localtime_s(&tm, &t);
    char buf[32];
    std::snprintf(
        buf,
        sizeof(buf),
        "%04d%02d%02d_%02d%02d%02d",
        tm.tm_year + 1900,
        tm.tm_mon + 1,
        tm.tm_mday,
        tm.tm_hour,
        tm.tm_min,
        tm.tm_sec
    );
    return buf;
}

bool readFile(fs::path const& p, std::string& out, std::string& err) {
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        err = "无法打开文件";
        return false;
    }
    f.seekg(0, std::ios::end);
    auto sz = f.tellg();
    if (sz < 0) {
        err = "读取文件失败";
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    f.seekg(0);
    if (sz > 0 && !f.read(out.data(), sz)) {
        err = "读取文件失败";
        return false;
    }
    return true;
}

bool writeFile(fs::path const& p, std::string_view data, std::string& err) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) {
        err = "无法写入文件（目录不可写？）";
        return false;
    }
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
    if (!f) {
        err = "写入文件失败";
        return false;
    }
    return true;
}

std::vector<std::string> listFilesIn(fs::path const& dir, std::string const& ext) {
    std::vector<std::string> out;
    std::error_code          ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return out;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        auto        u8   = it->path().filename().u8string();
        std::string name(reinterpret_cast<char const*>(u8.data()), u8.size());
        if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
            out.push_back(std::move(name));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// ---------------------------------------------------------------------------
// NBT 小工具
// ---------------------------------------------------------------------------

ListTag makeIntList(std::vector<int> const& vals) {
    std::vector<CompoundTagVariant> v;
    v.reserve(vals.size());
    for (int x : vals) v.emplace_back(x);
    return ListTag(std::move(v));
}

ListTag makeFilledIntList(size_t n, int val) {
    std::vector<CompoundTagVariant> v;
    v.reserve(n);
    for (size_t i = 0; i < n; ++i) v.emplace_back(val);
    return ListTag(std::move(v));
}

ListTag makeCompoundList(std::vector<CompoundTag> const& tags) {
    std::vector<CompoundTagVariant> v;
    v.reserve(tags.size());
    for (auto const& t : tags) v.emplace_back(t);
    return ListTag(std::move(v));
}

bool readIntListTag(ListTag& l, std::vector<int>& out) {
    out.clear();
    out.reserve(l.size());
    for (auto const& e : l) {
        if (!e || e.getId() != Tag::Int) return false;
        out.push_back(e.get<IntTag>().data);
    }
    return true;
}

bool readIntList(CompoundTagVariant& v, std::vector<int>& out) {
    if (v.getId() != Tag::List) return false;
    return readIntListTag(v.get<ListTag>(), out);
}

bool readVec3i(CompoundTagVariant& v, int& x, int& y, int& z) {
    std::vector<int> t;
    if (!readIntList(v, t) || t.size() != 3) return false;
    x = t[0];
    y = t[1];
    z = t[2];
    return true;
}

// 方块 → 调色板条目 {name, states}（states 来自 BlockState::toNBT）
CompoundTag makePaletteEntry(Block const& block) {
    CompoundTag entry;
    entry["name"] = CompoundTagVariant(std::string(block.getTypeName()));
    CompoundTag      states;
    BlockType const& bt   = block.getBlockType();
    ushort           data = block.getData();
    for (auto const& kv : bt.mStates.get()) {
        BlockStateInstance const& inst = kv.second;
        BlockState const&         st   = *inst.mState.get();
        int                       val  = static_cast<int>(inst.get<ushort>(data));
        // 用虚函数 _toNBT 取状态值（非虚的 BlockState::toNBT 在客户端 SDK 未导出符号）
        auto tag = st._toNBT(val);
        if (tag) {
            states.mTags.emplace(st.mName.get().getString(), CompoundTagVariant(UniqueTagPtr(std::move(tag))));
        }
    }
    entry["states"] = CompoundTagVariant(std::move(states));
    return entry;
}

// ---------------------------------------------------------------------------
// 作业模型
// ---------------------------------------------------------------------------

enum class JobKind {
    None,
    StructExport,
    StructImport,
    ChunkCopy,
    ChunkPaste,
    ClipSave,
    ClipLoad,
    HsaRead,
    HsaSave,
    HsaScan,
    HsaBatchAdd,
    HsaAddAt,
    HsaAddAtMany,
    HsaBlockAdd,
    BiomeList,
    BiomeProbe,
    BiomeFill,
};

struct Job {
    JobKind     kind = JobKind::None;
    std::string label;

    // 参数
    int         x1 = 0, y1 = 0, z1 = 0, x2 = 0, y2 = 0, z2 = 0;
    int         cx = 0, cz = 0; // 区块源
    int         tx = 0, tz = 0; // 区块目标
    int         dim = 0;
    int         ox = 0, oy = 0, oz = 0;
    bool        withEntities = true;
    std::string name;
    std::vector<HsaBox> hsaBoxes;

    // HSA 扫描
    int                      scanRadius = 6;
    int                      scanCount  = 0;
    int                      hsaType    = 1;
    int                      hsaHalf    = 8;
    int                      hsaYOff    = 1;
    bool                     hsaDuplicate = false; // 重复添加 HSA：false=替换目标区块原有 HSA；true=保留原有并原地追加（允许重复叠加）
    std::vector<HsaPoint>    points;
    int                      groupCount = 0;
    std::vector<HsaChunkHit> scanHits;

    // 区块粘贴：是否同时复制 HSA；剪贴板里是否有 HSA 信息；源/目标 HSA 数量（结果提示用）
    bool withHsa     = true;
    bool hasHsaInfo  = false;
    int  hsaOldCount = 0;
    int  hsaNewCount = 0;

    // 群系
    int                    biomeId         = 0;
    bool                   includeUnloaded = true;
    std::vector<SelOp>     selOps;
    int                    failCount       = 0;

    // 结果
    std::string result;
    bool        error = false;

    // 运行状态
    int          phase  = 0;
    size_t       cursor = 0;
    int          sx = 0, sy = 0, sz = 0;
    size_t       total = 0;
    std::vector<CompoundTag>              palette;
    std::unordered_map<std::string, int>  palMap;
    std::vector<int>                      indices;
    std::vector<std::pair<int, CompoundTag>> blockEntities;
    std::vector<CompoundTag>              entities;
    int          originX = 0, originY = 0, originZ = 0;

    // 应用阶段
    std::vector<Block const*> palBlocks;
    std::vector<char>         palAir;
    Block const*              airBlock = nullptr;
    int                       targetX = 0, targetY = 0, targetZ = 0;

    // 统计
    int placed = 0, cleared = 0, skipped = 0, beSet = 0, beMiss = 0, entTry = 0, entOk = 0;
};

struct State {
    std::mutex           mtx;
    Status               status;
    HsaState             hsa;
    bool                 hasClip = false;
    CompoundTag          clip;
    int                  clipDim = 0;
    int                  clipCx = 0, clipCz = 0;
    std::deque<Job>      pending;
    uint64_t             serial = 0;

    bool      pendingProbe = false;
    int       probeCx = 0, probeCz = 0, probeDim = 0;
    ProbeInfo probeInfo;
    uint64_t  probeGen = 0;

    std::vector<HsaChunkHit> hsaScan;
    uint64_t                 hsaScanGen = 0;

    // 群系
    std::vector<BiomeInfo> biomes;
    bool                   biomesLoaded = false;
    BiomeProbe             biomeProbe;
    uint64_t               biomeProbeGen = 0;

    // 可加载/可编辑范围（服务端已加载区块快照；地图「加载范围」叠层）
    LoadRange loadRange;
    uint64_t  loadRangeGen = 0;

    // 「已修改，退出重进后生效」提示（HSA / 群系写入成功后设置；离开世界时清空）
    std::string reloadHint;

    // 本模组自己的 HSA 覆盖存储（已停用，保留字段避免旧结构体布局变化）
    std::unordered_map<std::string, std::vector<HsaBox>> hsaOverrides;
    bool                                                 hsaOverridesLoaded = false;
};

State g;
Job   gJob;

// HSA 辅助函数（定义在文件后部；区块复制/粘贴会用到）
bool                 hsaReadDb(int cx, int cz, int dim, std::vector<HsaBox>& boxes, bool& keyFound, size_t& rawLen);
bool                 hsaWriteDb(int cx, int cz, int dim, std::vector<HsaBox> const& boxes);
std::vector<HsaBox>  readHsaMem(LevelChunk* chunk);

// 群系辅助（定义在文件后部）
Biome const* findBiomeById(BiomeRegistry& reg, int id);
void         ensureBiomeList(BiomeRegistry& reg);
std::string  stripBiomePrefix(std::string const& name);

void setRunning(Job const& job) {
    std::lock_guard<std::mutex> lock(g.mtx);
    g.status.running  = true;
    g.status.label    = job.label;
    g.status.progress = 0.0f;
    g.status.message.clear();
    g.status.error = false;
}

bool failJob(Job& job, std::string const& msg) {
    job.error  = true;
    job.result = msg;
    return true;
}

void setReloadHint(std::string const& msg) {
    std::lock_guard<std::mutex> lock(g.mtx);
    g.reloadHint = msg;
}

// ---------------------------------------------------------------------------
// 体积读写（结构导出 / 区块复制共用）
// ---------------------------------------------------------------------------

bool initReadVolume(Job& job, BlockSource& region, std::string& err) {
    if (job.kind == JobKind::ChunkCopy) {
        job.x1 = job.cx * 16;
        job.x2 = job.x1 + 15;
        job.z1 = job.cz * 16;
        job.z2 = job.z1 + 15;
        job.y1 = std::max<int>(region.mMinHeight, -64);
        job.y2 = std::min<int>(region.mMaxHeight, 319);
        job.withEntities = true;
    } else {
        job.y1 = std::max<int>(job.y1, std::max<int>(region.mMinHeight, -64));
        job.y2 = std::min<int>(job.y2, std::min<int>(region.mMaxHeight, 319));
        if (job.y2 < job.y1) {
            err = "区域无效（y 范围不在世界高度内）";
            return false;
        }
    }
    if (job.x2 < job.x1) std::swap(job.x1, job.x2);
    if (job.z2 < job.z1) std::swap(job.z1, job.z2);

    // 只允许操作服务端已加载的区块（未加载区块读出来全是空气，写入会触发加载/生成）
    for (int cx = job.x1 >> 4; cx <= job.x2 >> 4; ++cx) {
        for (int cz = job.z1 >> 4; cz <= job.z2 >> 4; ++cz) {
            if (!getLoadedChunk(region, cx, cz)) {
                err = "区块 (" + std::to_string(cx) + ", " + std::to_string(cz)
                    + ") 未加载（距离玩家太远，约 10 区块内才可用）；请靠近该区域再操作，或缩小选区";
                return false;
            }
        }
    }

    job.sx    = job.x2 - job.x1 + 1;
    job.sy    = job.y2 - job.y1 + 1;
    job.sz    = job.z2 - job.z1 + 1;
    job.total = static_cast<size_t>(job.sx) * job.sy * job.sz;
    job.originX = job.x1;
    job.originY = job.y1;
    job.originZ = job.z1;
    job.palette.clear();
    job.palMap.clear();
    job.indices.clear();
    job.blockEntities.clear();
    job.entities.clear();
    job.indices.reserve(job.total);
    job.cursor = 0;
    job.phase  = 1;
    return true;
}

bool stepReadVolume(Job& job, Clock::time_point deadline) {
    BlockSource* region = currentServerRegion();
    if (!region) return failJob(job, "单人服务端不可用");

    if (job.phase == 0) {
        std::string err;
        if (!initReadVolume(job, *region, err)) {
            return failJob(job, err.empty() ? "区域无效" : err);
        }
        if (job.total > kMaxVolumeCells || job.total == 0) {
            return failJob(
                job,
                "区域过大： " + std::to_string(job.sx) + "×" + std::to_string(job.sy) + "×" + std::to_string(job.sz)
                    + "（上限约 40 万格），请缩小选区或 y 范围"
            );
        }
    }

    if (job.phase == 1) {
        while (job.cursor < job.total) {
            size_t idx = job.cursor++;
            size_t rem = idx % (static_cast<size_t>(job.sy) * job.sz);
            int    x   = static_cast<int>(idx / (static_cast<size_t>(job.sy) * job.sz));
            int    y   = static_cast<int>(rem / job.sz);
            int    z   = static_cast<int>(rem % job.sz);
            BlockPos pos(job.x1 + x, job.y1 + y, job.z1 + z);

            Block const& blk = region->getBlock(pos);
            std::string  key = blk.getTypeName();
            key.push_back('|');
            key += std::to_string(static_cast<int>(blk.getData()));

            auto it = job.palMap.find(key);
            int  pi = 0;
            if (it == job.palMap.end()) {
                pi = static_cast<int>(job.palette.size());
                job.palMap.emplace(key, pi);
                job.palette.push_back(makePaletteEntry(blk));
            } else {
                pi = it->second;
            }
            job.indices.push_back(pi);

            if (!blk.isAir()) {
                if (BlockActor* be = region->getBlockEntity(pos)) {
                    CompoundTag tag;
                    SaveContext saveCtx{SaveContext::SaveUseCase::SaveToDisk};
                    if (be->save(tag, saveCtx)) {
                        job.blockEntities.emplace_back(static_cast<int>(idx), std::move(tag));
                    }
                }
            }

            if ((job.cursor & 255) == 0 && Clock::now() >= deadline) return false;
        }
        job.phase = 2;
    }

    if (job.phase == 2) {
        if (job.withEntities) {
            auto level = ll::service::getLevel();
            if (level) {
                for (auto const& owner : level->getEntities()) {
                    auto actorRef = owner.tryUnwrap<Actor>();
                    if (!actorRef) continue;
                    Actor& actor = *actorRef;
                    if (actor.isPlayer()) continue; // 玩家不随结构/区块复制
                    if (static_cast<int>(actor.getDimensionId()) != job.dim) continue;
                    auto const& p = actor.getPosition();
                    if (p.x < job.x1 || p.x >= job.x2 + 1) continue;
                    if (p.y < job.y1 || p.y >= job.y2 + 1) continue;
                    if (p.z < job.z1 || p.z >= job.z2 + 1) continue;
                    CompoundTag tag;
                    if (actor.save(tag)) job.entities.push_back(std::move(tag));
                }
            }
        }
        job.phase = 3;
    }

    if (job.phase == 3) {
        if (job.kind == JobKind::StructExport) {
            // 构建 mcstructure
            CompoundTag root;
            root["format_version"] = CompoundTagVariant(1);
            {
                std::vector<CompoundTagVariant> v;
                v.emplace_back(job.sx);
                v.emplace_back(job.sy);
                v.emplace_back(job.sz);
                root["size"] = CompoundTagVariant(ListTag(std::move(v)));
            }
            {
                std::vector<CompoundTagVariant> v;
                v.emplace_back(job.originX);
                v.emplace_back(job.originY);
                v.emplace_back(job.originZ);
                root["structure_world_origin"] = CompoundTagVariant(ListTag(std::move(v)));
            }
            CompoundTag structure;
            {
                std::vector<CompoundTagVariant> outer;
                outer.emplace_back(makeIntList(job.indices));
                outer.emplace_back(makeFilledIntList(job.indices.size(), -1));
                structure["block_indices"] = CompoundTagVariant(ListTag(std::move(outer)));
            }
            structure["entities"] = CompoundTagVariant(makeCompoundList(job.entities));
            {
                CompoundTag palette;
                CompoundTag def;
                def["block_palette"] = CompoundTagVariant(makeCompoundList(job.palette));
                CompoundTag bpd;
                for (auto const& [cellIdx, tag] : job.blockEntities) {
                    CompoundTag entry;
                    entry["block_entity_data"] = CompoundTagVariant(tag);
                    bpd.mTags.emplace(std::to_string(cellIdx), CompoundTagVariant(std::move(entry)));
                }
                def["block_position_data"] = CompoundTagVariant(std::move(bpd));
                palette["default"]         = CompoundTagVariant(std::move(def));
                structure["palette"]       = CompoundTagVariant(std::move(palette));
            }
            root["structure"] = CompoundTagVariant(std::move(structure));

            std::string fname = sanitizeName(job.name.empty() ? "struct_" + nowStamp() : job.name);
            fs::path    file  = structuresDir() / utf8Path(fname + ".mcstructure");
            std::string err;
            if (!writeFile(file, root.toBinaryNbt(true), err)) {
                return failJob(job, "导出失败：" + err);
            }
            job.result = "已导出结构 " + fname + ".mcstructure（" + std::to_string(job.sx) + "×" + std::to_string(job.sy)
                       + "×" + std::to_string(job.sz) + "，调色板 " + std::to_string(job.palette.size()) + " 种，方块实体 "
                       + std::to_string(job.blockEntities.size()) + "，实体 " + std::to_string(job.entities.size()) + "）";
        } else {
            // 区块复制 → 剪贴板（区块数据格式）
            CompoundTag data;
            data["dim"] = CompoundTagVariant(job.dim);
            {
                std::vector<CompoundTagVariant> v;
                v.emplace_back(job.originX);
                v.emplace_back(job.originY);
                v.emplace_back(job.originZ);
                data["origin"] = CompoundTagVariant(ListTag(std::move(v)));
            }
            {
                std::vector<CompoundTagVariant> v;
                v.emplace_back(job.sx);
                v.emplace_back(job.sy);
                v.emplace_back(job.sz);
                data["size"] = CompoundTagVariant(ListTag(std::move(v)));
            }
            data["palette"] = CompoundTagVariant(makeCompoundList(job.palette));
            data["indices"] = CompoundTagVariant(makeIntList(job.indices));
            {
                CompoundTag bpd;
                for (auto const& [cellIdx, tag] : job.blockEntities) {
                    CompoundTag entry;
                    entry["block_entity_data"] = CompoundTagVariant(tag);
                    bpd.mTags.emplace(std::to_string(cellIdx), CompoundTagVariant(std::move(entry)));
                }
                data["block_position_data"] = CompoundTagVariant(std::move(bpd));
            }
            data["entities"] = CompoundTagVariant(makeCompoundList(job.entities));

            // HSA：把源区块的 HSA 一起复制（存成区块内相对坐标：x/z 相对区块原点，y 保留世界坐标）
            {
                std::vector<HsaBox> srcHsa;
                {
                    bool   kf = false;
                    size_t rl = 0;
                    hsaReadDb(job.cx, job.cz, job.dim, srcHsa, kf, rl);
                }
                if (srcHsa.empty()) {
                    // 本次会话新生成、尚未写 DB 的结构 HSA 在内存里，也一起带上
                    if (LevelChunk* ch = getLoadedChunk(*region, job.cx, job.cz)) srcHsa = readHsaMem(ch);
                }
                std::vector<CompoundTagVariant> hsaList;
                for (auto const& b : srcHsa) {
                    CompoundTag h;
                    h["x1"]   = CompoundTagVariant(b.x1 - job.originX);
                    h["y1"]   = CompoundTagVariant(b.y1);
                    h["z1"]   = CompoundTagVariant(b.z1 - job.originZ);
                    h["x2"]   = CompoundTagVariant(b.x2 - job.originX);
                    h["y2"]   = CompoundTagVariant(b.y2);
                    h["z2"]   = CompoundTagVariant(b.z2 - job.originZ);
                    h["type"] = CompoundTagVariant(b.type);
                    hsaList.emplace_back(std::move(h));
                }
                data["hsa"]     = CompoundTagVariant(ListTag(std::move(hsaList)));
                job.hsaNewCount = static_cast<int>(srcHsa.size());
            }

            {
                std::lock_guard<std::mutex> lock(g.mtx);
                g.clip    = std::move(data);
                g.hasClip = true;
                g.clipDim = job.dim;
                g.clipCx  = job.cx;
                g.clipCz  = job.cz;
            }
            job.result = "已复制区块 (" + std::to_string(job.cx) + ", " + std::to_string(job.cz) + ") 到剪贴板（"
                       + std::to_string(job.sx) + "×" + std::to_string(job.sy) + "×" + std::to_string(job.sz)
                       + "，调色板 " + std::to_string(job.palette.size()) + " 种，方块实体 "
                       + std::to_string(job.blockEntities.size()) + "，实体 " + std::to_string(job.entities.size())
                       + "，HSA " + std::to_string(job.hsaNewCount) + " 个）";
        }
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// 体积解析（mcstructure / 区块数据）
// ---------------------------------------------------------------------------

bool parsePaletteAndExtras(
    CompoundTag&                    container,
    bool                            isStructure,
    Job&                            job,
    std::string&                    err
) {
    job.palette.clear();
    job.blockEntities.clear();
    job.entities.clear();

    if (isStructure) {
        auto& palV = container["palette"];
        if (palV.getId() != Tag::Compound) {
            err = "缺少 palette";
            return false;
        }
        auto& pal = palV.get<CompoundTag>();
        auto& defV = pal["default"];
        if (defV.getId() != Tag::Compound) {
            err = "缺少 palette.default";
            return false;
        }
        auto& def = defV.get<CompoundTag>();
        auto& bpV = def["block_palette"];
        if (bpV.getId() != Tag::List) {
            err = "缺少 block_palette";
            return false;
        }
        for (auto const& e : bpV.get<ListTag>()) {
            if (!e || e.getId() != Tag::Compound) continue;
            job.palette.push_back(e.get<CompoundTag>());
        }
        if (job.palette.empty()) {
            err = "block_palette 为空";
            return false;
        }
        auto& bpdV = def["block_position_data"];
        if (bpdV.getId() == Tag::Compound) {
            for (auto const& kv : bpdV.get<CompoundTag>().mTags) {
                if (kv.second.getId() != Tag::Compound) continue;
                auto& entry = kv.second.get<CompoundTag>();
                auto& bev   = entry["block_entity_data"];
                if (bev.getId() != Tag::Compound) continue;
                int idx = 0;
                try {
                    idx = std::stoi(kv.first);
                } catch (...) {
                    continue;
                }
                job.blockEntities.emplace_back(idx, bev.get<CompoundTag>());
            }
        }
        auto& entV = container["entities"];
        if (entV.getId() == Tag::List) {
            for (auto const& e : entV.get<ListTag>()) {
                if (e && e.getId() == Tag::Compound) job.entities.push_back(e.get<CompoundTag>());
            }
        }
    } else {
        auto& palV = container["palette"];
        if (palV.getId() != Tag::List) {
            err = "剪贴板数据缺少 palette";
            return false;
        }
        for (auto const& e : palV.get<ListTag>()) {
            if (!e || e.getId() != Tag::Compound) continue;
            job.palette.push_back(e.get<CompoundTag>());
        }
        if (job.palette.empty()) {
            err = "剪贴板 palette 为空";
            return false;
        }
        auto& bpdV = container["block_position_data"];
        if (bpdV.getId() == Tag::Compound) {
            for (auto const& kv : bpdV.get<CompoundTag>().mTags) {
                if (kv.second.getId() != Tag::Compound) continue;
                auto& entry = kv.second.get<CompoundTag>();
                auto& bev   = entry["block_entity_data"];
                if (bev.getId() != Tag::Compound) continue;
                int idx = 0;
                try {
                    idx = std::stoi(kv.first);
                } catch (...) {
                    continue;
                }
                job.blockEntities.emplace_back(idx, bev.get<CompoundTag>());
            }
        }
        auto& entV = container["entities"];
        if (entV.getId() == Tag::List) {
            for (auto const& e : entV.get<ListTag>()) {
                if (e && e.getId() == Tag::Compound) job.entities.push_back(e.get<CompoundTag>());
            }
        }
    }
    return true;
}

bool parseMcstructure(CompoundTag& root, Job& job, std::string& err) {
    auto& fvV = root["format_version"];
    if (fvV.getId() != Tag::Int) {
        err = "缺少 format_version";
        return false;
    }
    int fv = fvV.get<IntTag>().data;
    if (fv != 1) {
        err = "不支持的 format_version=" + std::to_string(fv) + "（仅支持 1）";
        return false;
    }
    if (!readVec3i(root["size"], job.sx, job.sy, job.sz) || job.sx <= 0 || job.sy <= 0 || job.sz <= 0) {
        err = "size 字段无效";
        return false;
    }
    job.total = static_cast<size_t>(job.sx) * job.sy * job.sz;
    if (job.total > kMaxVolumeCells) {
        err = "结构过大（超过 40 万格上限）";
        return false;
    }
    job.originX = job.originY = job.originZ = 0;
    readVec3i(root["structure_world_origin"], job.originX, job.originY, job.originZ);

    auto& stV = root["structure"];
    if (stV.getId() != Tag::Compound) {
        err = "缺少 structure";
        return false;
    }
    auto& st = stV.get<CompoundTag>();

    auto& biV = st["block_indices"];
    if (biV.getId() != Tag::List) {
        err = "缺少 block_indices";
        return false;
    }
    auto& bi = biV.get<ListTag>();
    if (bi.empty() || !bi[0] || bi[0].getId() != Tag::List) {
        err = "block_indices 第一层缺失";
        return false;
    }
    {
        std::vector<int> tmp;
        if (!readIntListTag(bi[0].get<ListTag>(), tmp)) {
            err = "block_indices 第一层元素不是 Int";
            return false;
        }
        if (tmp.size() != job.total) {
            err = "block_indices 长度（" + std::to_string(tmp.size()) + "）与 size 乘积（" + std::to_string(job.total)
                + "）不一致";
            return false;
        }
        job.indices = std::move(tmp);
    }
    return parsePaletteAndExtras(st, true, job, err);
}

bool parseChunkData(CompoundTag& root, Job& job, std::string& err) {
    job.dim = root["dim"].getId() == Tag::Int ? root["dim"].get<IntTag>().data : 0;
    job.originX = job.originY = job.originZ = 0;
    if (!readVec3i(root["origin"], job.originX, job.originY, job.originZ)) {
        err = "剪贴板数据缺少 origin";
        return false;
    }
    if (!readVec3i(root["size"], job.sx, job.sy, job.sz) || job.sx <= 0 || job.sy <= 0 || job.sz <= 0) {
        err = "剪贴板数据 size 无效";
        return false;
    }
    job.total = static_cast<size_t>(job.sx) * job.sy * job.sz;
    if (job.total > kMaxVolumeCells) {
        err = "剪贴板数据过大";
        return false;
    }
    {
        std::vector<int> tmp;
        if (!readIntList(root["indices"], tmp)) {
            err = "剪贴板数据缺少 indices";
            return false;
        }
        if (tmp.size() != job.total) {
            err = "剪贴板数据 indices 长度与 size 不一致";
            return false;
        }
        job.indices = std::move(tmp);
    }
    // HSA（可选）：x/z 为区块内相对坐标、y 为世界坐标；旧剪贴板文件可能没有该字段
    job.hasHsaInfo = false;
    job.hsaBoxes.clear();
    {
        auto& hv = root["hsa"];
        if (hv.getId() == Tag::List) {
            job.hasHsaInfo = true;
            for (auto const& e : hv.get<ListTag>()) {
                if (!e || e.getId() != Tag::Compound) continue;
                auto& hc = e.get<CompoundTag>();
                auto  gi = [&](char const* n) {
                    auto& v = hc[std::string_view(n)];
                    return v.getId() == Tag::Int ? v.get<IntTag>().data : 0;
                };
                HsaBox b;
                b.x1   = gi("x1");
                b.y1   = gi("y1");
                b.z1   = gi("z1");
                b.x2   = gi("x2");
                b.y2   = gi("y2");
                b.z2   = gi("z2");
                b.type = gi("type");
                job.hsaBoxes.push_back(b);
            }
        }
    }
    return parsePaletteAndExtras(root, false, job, err);
}

// ---------------------------------------------------------------------------
// 体积应用（结构导入 / 区块粘贴共用）
// ---------------------------------------------------------------------------

bool stepApplyVolume(Job& job, Clock::time_point deadline) {
    BlockSource* region = currentServerRegion();
    if (!region) return failJob(job, "单人服务端不可用");
    auto level = ll::service::getLevel();
    if (!level) return failJob(job, "单人服务端不可用");

    if (job.phase == 0) {
        // 准备要写入的内容（由调用请求方写入 job 的临时文件路径 / 剪贴板）
        if (job.kind == JobKind::StructImport) {
            std::string data, err;
            fs::path    file = utf8Path(job.name);
            if (file.is_relative()) file = structuresDir() / file;
            if (!readFile(file, data, err)) return failJob(job, "读取结构文件失败：" + err);
            auto parsed = CompoundTag::fromBinaryNbt(data, true);
            if (!parsed) return failJob(job, "结构文件不是合法 NBT");
            if (!parseMcstructure(*parsed, job, err)) return failJob(job, "结构文件格式错误：" + err);
            job.targetX = job.ox;
            job.targetY = job.oy;
            job.targetZ = job.oz;
        } else {
            CompoundTag data;
            {
                std::lock_guard<std::mutex> lock(g.mtx);
                if (!g.hasClip) return failJob(job, "剪贴板为空（先复制区块或读取区块文件）");
                data = g.clip;
            }
            std::string err;
            if (!parseChunkData(data, job, err)) return failJob(job, "剪贴板数据损坏：" + err);
            job.targetX = job.tx * 16;
            job.targetY = job.originY;
            job.targetZ = job.tz * 16;
        }
        // 目标区块必须已在服务端加载，否则批量 setBlock 会触发区块加载/生成甚至与服务器线程冲突
        {
            int const x2 = job.targetX + job.sx - 1;
            int const z2 = job.targetZ + job.sz - 1;
            for (int cx = job.targetX >> 4; cx <= x2 >> 4; ++cx) {
                for (int cz = job.targetZ >> 4; cz <= z2 >> 4; ++cz) {
                    if (!getLoadedChunk(*region, cx, cz)) {
                        return failJob(
                            job,
                            "目标区块 (" + std::to_string(cx) + ", " + std::to_string(cz)
                                + ") 未加载；请靠近目标区域再操作（约 10 区块内），或把落点改为玩家位置"
                        );
                    }
                }
            }
        }
        job.phase = 1;
    }

    if (job.phase == 1) {
        job.palBlocks.clear();
        job.palAir.clear();
        job.palBlocks.resize(job.palette.size(), nullptr);
        job.palAir.resize(job.palette.size(), 0);
        for (size_t i = 0; i < job.palette.size(); ++i) {
            auto ref = Block::tryGetFromRegistry(job.palette[i]);
            if (ref) {
                Block const* blk = &ref.value();
                job.palBlocks[i] = blk;
                job.palAir[i]    = blk->isAir() ? 1 : 0;
            }
        }
        auto airRef = Block::tryGetFromRegistry(HashedString("minecraft:air"));
        job.airBlock = airRef ? &airRef.value() : nullptr;

        job.placed = 0;
        job.cleared = 0;
        job.skipped = 0;
        job.beSet = 0;
        job.beMiss = 0;
        job.entTry = 0;
        job.entOk = 0;
        job.cursor = 0;
        job.phase  = 2;
    }

    if (job.phase == 2) {
        while (job.cursor < job.total) {
            size_t idx = job.cursor++;
            size_t rem = idx % (static_cast<size_t>(job.sy) * job.sz);
            int    x   = static_cast<int>(idx / (static_cast<size_t>(job.sy) * job.sz));
            int    y   = static_cast<int>(rem / job.sz);
            int    z   = static_cast<int>(rem % job.sz);
            int    wy  = job.targetY + y;
            if (wy < region->mMinHeight || wy > region->mMaxHeight) continue;
            int pi = job.indices[idx];
            if (pi < 0) continue; // -1 = 保留原方块
            if (pi >= static_cast<int>(job.palBlocks.size())) continue;
            Block const* src = job.palBlocks[pi];
            if (!src) {
                ++job.skipped;
                continue;
            }
            BlockPos            pos(job.targetX + x, wy, job.targetZ + z);
            BlockChangeContext  ctx{};
            if (job.palAir[pi]) {
                Block const& cur = region->getBlock(pos);
                if (cur.isAir()) continue;
                if (job.airBlock) {
                    region->setBlock(pos, *job.airBlock, 3, nullptr, ctx);
                    ++job.cleared;
                }
            } else {
                region->setBlock(pos, *src, 3, nullptr, ctx);
                ++job.placed;
            }
            if ((job.cursor & 127) == 0 && Clock::now() >= deadline) return false;
        }
        job.phase = 3;
    }

    if (job.phase == 3) {
        DefaultDataLoadHelper helper{};
        for (auto& [cellIdx, tag] : job.blockEntities) {
            if (cellIdx < 0 || static_cast<size_t>(cellIdx) >= job.total) {
                ++job.beMiss;
                continue;
            }
            size_t rem = static_cast<size_t>(cellIdx) % (static_cast<size_t>(job.sy) * job.sz);
            int    x   = static_cast<int>(static_cast<size_t>(cellIdx) / (static_cast<size_t>(job.sy) * job.sz));
            int    y   = static_cast<int>(rem / job.sz);
            int    z   = static_cast<int>(rem % job.sz);
            int    wx = job.targetX + x, wy = job.targetY + y, wz = job.targetZ + z;
            if (wy < region->mMinHeight || wy > region->mMaxHeight) {
                ++job.beMiss;
                continue;
            }
            BlockPos pos(wx, wy, wz);
            // 修正 x/y/z 为落点坐标
            tag["x"] = CompoundTagVariant(wx);
            tag["y"] = CompoundTagVariant(wy);
            tag["z"] = CompoundTagVariant(wz);
            if (BlockActor* be = region->getBlockEntity(pos)) {
                be->load(*level, tag, helper);
                ++job.beSet;
            } else {
                ++job.beMiss;
            }
        }
        job.phase = 4;
    }

    if (job.phase == 4) {
        if (job.withEntities && !job.entities.empty()) {
            int dx = job.targetX - job.originX;
            int dy = job.targetY - job.originY;
            int dz = job.targetZ - job.originZ;
            for (auto& tag : job.entities) {
                ++job.entTry;
                auto& pv = tag["Pos"];
                if (pv.getId() == Tag::List) {
                    auto& l = pv.get<ListTag>();
                    if (l.size() >= 3 && l[0] && l[1] && l[2] && l[0].getId() == Tag::Float) {
                        float px = l[0].get<FloatTag>().data;
                        float py = l[1].get<FloatTag>().data;
                        float pz = l[2].get<FloatTag>().data;
                        l[0] = CompoundTagVariant(px + static_cast<float>(dx));
                        l[1] = CompoundTagVariant(py + static_cast<float>(dy));
                        l[2] = CompoundTagVariant(pz + static_cast<float>(dz));
                    }
                }
                auto actor = region->spawnActor(tag);
                if (actor) ++job.entOk;
            }
        }

        // HSA：把源区块的 HSA 按“区块内相对坐标不变”搬到目标区块（替换目标原有 HSA）
        if (job.kind == JobKind::ChunkPaste && job.withHsa && job.hasHsaInfo) {
            std::vector<HsaBox> targetBoxes;
            for (auto const& b : job.hsaBoxes) {
                HsaBox nb;
                nb.x1   = job.targetX + b.x1;
                nb.y1   = b.y1;
                nb.z1   = job.targetZ + b.z1;
                nb.x2   = job.targetX + b.x2;
                nb.y2   = b.y2;
                nb.z2   = job.targetZ + b.z2;
                nb.type = b.type;
                targetBoxes.push_back(nb);
            }
            std::vector<HsaBox> old;
            {
                bool   kf = false;
                size_t rl = 0;
                hsaReadDb(job.tx, job.tz, job.dim, old, kf, rl);
            }
            hsaWriteDb(job.tx, job.tz, job.dim, targetBoxes);
            job.hsaOldCount = static_cast<int>(old.size());
            job.hsaNewCount = static_cast<int>(targetBoxes.size());
            {
                std::lock_guard<std::mutex> lock(g.mtx);
                if (g.hsa.valid && g.hsa.cx == job.tx && g.hsa.cz == job.tz && g.hsa.dim == job.dim) {
                    g.hsa.boxes      = targetBoxes;
                    g.hsa.generation = ++g.serial;
                }
            }
            diag::log(
                "ChunkPaste HSA: target=(%d,%d) dim=%d copied=%zu replacedOld=%zu",
                job.tx,
                job.tz,
                job.dim,
                targetBoxes.size(),
                old.size()
            );
        }

        std::string msg = "已写入方块 " + std::to_string(job.placed) + "、清除 " + std::to_string(job.cleared);
        if (job.skipped > 0) msg += "、跳过未知方块 " + std::to_string(job.skipped);
        msg += "；方块实体 " + std::to_string(job.beSet);
        if (job.beMiss > 0) msg += "（" + std::to_string(job.beMiss) + " 个落点无方块实体被跳过）";
        if (job.withEntities && job.entTry > 0) {
            msg += "；实体 " + std::to_string(job.entOk) + "/" + std::to_string(job.entTry);
        }
        if (job.kind == JobKind::ChunkPaste) {
            if (job.withHsa && job.hasHsaInfo) {
                msg += "；HSA " + std::to_string(job.hsaNewCount) + " 个（替换目标原有 " + std::to_string(job.hsaOldCount)
                     + " 个，区块内相对位置不变）";
            } else if (job.withHsa && !job.hasHsaInfo) {
                msg += "；剪贴板不含 HSA 信息（旧剪贴板文件），未改动目标 HSA";
            } else if (!job.withHsa) {
                msg += "；未复制 HSA";
            }
        }
        job.result = msg;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// 剪贴板文件 / HSA
// ---------------------------------------------------------------------------

bool stepClipboardFile(Job& job) {
    if (job.kind == JobKind::ClipSave) {
        CompoundTag data;
        {
            std::lock_guard<std::mutex> lock(g.mtx);
            if (!g.hasClip) return failJob(job, "剪贴板为空（先复制区块）");
            data = g.clip;
        }
        std::string fname = sanitizeName(job.name.empty() ? "chunk_" + nowStamp() : job.name);
        fs::path    file  = chunksDir() / utf8Path(fname + ".bedichunk");
        std::string err;
        if (!writeFile(file, data.toBinaryNbt(true), err)) return failJob(job, "保存失败：" + err);
        job.result = "已保存区块剪贴板到 chunks/" + fname + ".bedichunk";
        return true;
    }
    // ClipLoad
    std::string data, err;
    fs::path    file = utf8Path(job.name);
    if (file.is_relative()) file = chunksDir() / file;
    if (!readFile(file, data, err)) return failJob(job, "读取失败：" + err);
    auto parsed = CompoundTag::fromBinaryNbt(data, true);
    if (!parsed) return failJob(job, "文件不是合法 NBT");
    Job tmp;
    tmp.kind = JobKind::ChunkPaste;
    std::string perr;
    if (!parseChunkData(*parsed, tmp, perr)) return failJob(job, "区块文件格式错误：" + perr);
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        g.clip    = std::move(*parsed);
        g.hasClip = true;
        g.clipDim = tmp.dim;
    }
    job.result = "已加载区块文件到剪贴板（" + std::to_string(tmp.sx) + "×" + std::to_string(tmp.sy) + "×"
               + std::to_string(tmp.sz) + "，方块实体 " + std::to_string(tmp.blockEntities.size()) + "，实体 "
               + std::to_string(tmp.entities.size()) + "）";
    return true;
}

// ---------------------------------------------------------------------------
// HSA（硬编码出生区域）：参考 BedrockMap / bedrock-level 的做法，
// 直接读写 LevelDB 里区块键类型 57（HardCodedSpawnAreas）的二进制负载：
//   key     = [x:i32 LE][z:i32 LE]（dim != 0 时再跟 [dim:i32 LE]）+ 1 字节类型 0x39
//   payload = [count:i32 LE] + count × ([minx/miny/minz/maxx/maxy/maxz: 6×i32 LE] + [type:u8])
// 未加载的区块也能读；已加载的区块额外同步内存并 saveLiveChunk。
// ---------------------------------------------------------------------------

void appendI32LE(std::string& s, int v) {
    uint32_t u = static_cast<uint32_t>(v);
    s.push_back(static_cast<char>(u & 0xFF));
    s.push_back(static_cast<char>((u >> 8) & 0xFF));
    s.push_back(static_cast<char>((u >> 16) & 0xFF));
    s.push_back(static_cast<char>((u >> 24) & 0xFF));
}

int readI32LE(std::string const& s, size_t off) {
    uint32_t u = static_cast<uint32_t>(static_cast<unsigned char>(s[off]))
               | (static_cast<uint32_t>(static_cast<unsigned char>(s[off + 1])) << 8)
               | (static_cast<uint32_t>(static_cast<unsigned char>(s[off + 2])) << 16)
               | (static_cast<uint32_t>(static_cast<unsigned char>(s[off + 3])) << 24);
    return static_cast<int>(u);
}

std::string hsaDbKey(int cx, int cz, int dim) {
    std::string k;
    k.reserve(13);
    appendI32LE(k, cx);
    appendI32LE(k, cz);
    if (dim != 0) appendI32LE(k, dim);
    k.push_back(static_cast<char>(57)); // HardCodedSpawnAreas
    return k;
}

// 通用区块键（探测 LevelDB 原始读写是否正常用）
std::string chunkDbKey(int cx, int cz, int dim, int type, int yIndex = -1) {
    std::string k;
    k.reserve(14);
    appendI32LE(k, cx);
    appendI32LE(k, cz);
    if (dim != 0) appendI32LE(k, dim);
    k.push_back(static_cast<char>(type));
    if (yIndex >= 0) k.push_back(static_cast<char>(yIndex));
    return k;
}

// 返回 [是否存在, 长度]（仅用于诊断日志）
std::pair<bool, size_t> dbKeyInfo(std::string const& key) {
    auto db = ll::service::getDBStorage();
    if (!db) return {false, 0};
    std::string buf;
    if (!db->loadData(key, buf, DBHelpers::Category::Chunk)) return {false, 0};
    return {true, buf.size()};
}

constexpr size_t kHsaBoxSize = 25; // 6×i32 + 1 字节类型

bool parseHsaRaw(std::string const& raw, std::vector<HsaBox>& out) {
    out.clear();
    if (raw.size() < 4) return false;
    int const count = readI32LE(raw, 0);
    if (count < 0 || raw.size() != 4 + static_cast<size_t>(count) * kHsaBoxSize) return false;
    out.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        size_t p = 4 + static_cast<size_t>(i) * kHsaBoxSize;
        HsaBox b;
        b.x1   = readI32LE(raw, p);
        b.y1   = readI32LE(raw, p + 4);
        b.z1   = readI32LE(raw, p + 8);
        b.x2   = readI32LE(raw, p + 12);
        b.y2   = readI32LE(raw, p + 16);
        b.z2   = readI32LE(raw, p + 20);
        b.type = static_cast<int>(static_cast<unsigned char>(raw[p + 24]));
        out.push_back(b);
    }
    return true;
}

std::string buildHsaRaw(std::vector<HsaBox> const& boxes) {
    std::string out;
    out.reserve(4 + boxes.size() * kHsaBoxSize);
    appendI32LE(out, static_cast<int>(boxes.size()));
    for (auto const& b : boxes) {
        appendI32LE(out, std::min(b.x1, b.x2));
        appendI32LE(out, std::min(b.y1, b.y2));
        appendI32LE(out, std::min(b.z1, b.z2));
        appendI32LE(out, std::max(b.x1, b.x2));
        appendI32LE(out, std::max(b.y1, b.y2));
        appendI32LE(out, std::max(b.z1, b.z2));
        out.push_back(static_cast<char>(b.type & 0xFF));
    }
    return out;
}

// 把 HSA 盒子按位置排序（stable）：相同/重复盒子相邻排列，便于读取列表与 CoralFans /hsa list 查看叠加上限；
// 不改变盒子内容与数量，只调整顺序。
void normalizeHsaOrder(std::vector<HsaBox>& boxes) {
    std::stable_sort(boxes.begin(), boxes.end(), [](HsaBox const& a, HsaBox const& b) {
        if (a.x1 != b.x1) return a.x1 < b.x1;
        if (a.y1 != b.y1) return a.y1 < b.y1;
        if (a.z1 != b.z1) return a.z1 < b.z1;
        if (a.x2 != b.x2) return a.x2 < b.x2;
        if (a.y2 != b.y2) return a.y2 < b.y2;
        if (a.z2 != b.z2) return a.z2 < b.z2;
        return a.type < b.type;
    });
}

// 从 LevelDB 读 HSA；返回是否成功读到并解析（raw 存在即成功，空列表也算成功）
bool hsaReadDb(int cx, int cz, int dim, std::vector<HsaBox>& boxes, bool& keyFound, size_t& rawLen) {
    keyFound = false;
    rawLen   = 0;
    boxes.clear();
    auto db = ll::service::getDBStorage();
    if (!db) return false;
    std::string raw;
    if (!db->loadData(hsaDbKey(cx, cz, dim), raw, DBHelpers::Category::Chunk)) return false;
    keyFound = true;
    rawLen   = raw.size();
    if (!parseHsaRaw(raw, boxes)) return false;
    return true;
}

bool hsaWriteDb(int cx, int cz, int dim, std::vector<HsaBox> const& boxes) {
    auto db = ll::service::getDBStorage();
    if (!db) return false;
    std::string raw = buildHsaRaw(boxes);
    db->saveData(hsaDbKey(cx, cz, dim), std::move(raw), DBHelpers::Category::Chunk);
    return true;
}

std::vector<HsaBox> readHsaMem(LevelChunk* chunk) {
    std::vector<HsaBox> out;
    if (!chunk) return out;
    for (auto& area : chunk->mSpawningAreas.get()) {
        auto const& box = area.aabb.get();
        HsaBox      b;
        b.x1   = box.min.x;
        b.y1   = box.min.y;
        b.z1   = box.min.z;
        b.x2   = box.max.x;
        b.y2   = box.max.y;
        b.z2   = box.max.z;
        b.type = static_cast<int>(area.type); // enum 标量字段直接是值（TypedStorage 对 scalar 退化为 T）
        out.push_back(b);
    }
    return out;
}

void writeHsaMem(LevelChunk* chunk, std::vector<HsaBox> const& boxes) {
    if (!chunk) return;
    chunk->mSpawningAreas.get().clear();
    for (auto const& b : boxes) {
        LevelChunk::SpawningArea sa;
        sa.aabb.get() = BoundingBox(
            BlockPos(std::min(b.x1, b.x2), std::min(b.y1, b.y2), std::min(b.z1, b.z2)),
            BlockPos(std::max(b.x1, b.x2), std::max(b.y1, b.y2), std::max(b.z1, b.z2))
        );
        sa.type = static_cast<HardcodedSpawnAreaType>(b.type);
        chunk->mSpawningAreas.get().push_back(std::move(sa));
    }
}

// ---- 本模组 HSA 覆盖存储 ----
// 1.21.10 起游戏不再把 HSA 写入世界数据库（MCPE-182541），也不从数据库加载；
// 本模组把用户编辑的 HSA 存到 mods/BediEditor/hsa_edits.bin，并在区块加载时写回区块内存，
// 这样 HSA 编辑在新区块/新版本里也能生效并在重进游戏后自动恢复。
std::string overrideKey(int dim, int cx, int cz) {
    return std::to_string(dim) + "," + std::to_string(cx) + "," + std::to_string(cz);
}

void normalizeHsaBoxes(std::vector<HsaBox>& boxes) {
    for (auto& b : boxes) {
        int x1 = std::min(b.x1, b.x2), x2 = std::max(b.x1, b.x2);
        int y1 = std::min(b.y1, b.y2), y2 = std::max(b.y1, b.y2);
        int z1 = std::min(b.z1, b.z2), z2 = std::max(b.z1, b.z2);
        b.x1 = x1;
        b.x2 = x2;
        b.y1 = y1;
        b.y2 = y2;
        b.z1 = z1;
        b.z2 = z2;
    }
}

bool sameHsaBoxes(std::vector<HsaBox> const& a, std::vector<HsaBox> const& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        auto const& x = a[i];
        auto const& y = b[i];
        if (x.x1 != y.x1 || x.y1 != y.y1 || x.z1 != y.z1 || x.x2 != y.x2 || x.y2 != y.y2 || x.z2 != y.z2
            || x.type != y.type) {
            return false;
        }
    }
    return true;
}

fs::path hsaEditsFile() { return modDir() / "hsa_edits.bin"; }

void loadHsaOverrides() {
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        if (g.hsaOverridesLoaded) return;
        g.hsaOverridesLoaded = true;
    }
    std::string data, err;
    if (!readFile(hsaEditsFile(), data, err)) return; // 没有文件 = 无覆盖
    auto parsed = CompoundTag::fromBinaryNbt(data, true);
    if (!parsed) {
        diag::log("HSA overrides: 文件格式错误，已忽略");
        return;
    }
    std::unordered_map<std::string, std::vector<HsaBox>> out;
    auto& listV = (*parsed)["overrides"];
    if (listV.getId() == Tag::List) {
        for (auto const& e : listV.get<ListTag>()) {
            if (!e || e.getId() != Tag::Compound) continue;
            auto& c   = e.get<CompoundTag>();
            int   dim = c["dim"].getId() == Tag::Int ? c["dim"].get<IntTag>().data : 0;
            int   cx  = c["cx"].getId() == Tag::Int ? c["cx"].get<IntTag>().data : 0;
            int   cz  = c["cz"].getId() == Tag::Int ? c["cz"].get<IntTag>().data : 0;
            std::vector<HsaBox> boxes;
            auto&               bv = c["boxes"];
            if (bv.getId() == Tag::List) {
                for (auto const& be : bv.get<ListTag>()) {
                    if (!be || be.getId() != Tag::Compound) continue;
                    auto& bc = be.get<CompoundTag>();
                    auto  gi = [&](char const* n) {
                        auto& v = bc[std::string_view(n)];
                        return v.getId() == Tag::Int ? v.get<IntTag>().data : 0;
                    };
                    HsaBox b;
                    b.x1   = gi("x1");
                    b.y1   = gi("y1");
                    b.z1   = gi("z1");
                    b.x2   = gi("x2");
                    b.y2   = gi("y2");
                    b.z2   = gi("z2");
                    b.type = gi("type");
                    boxes.push_back(b);
                }
            }
            if (!boxes.empty()) out.emplace(overrideKey(dim, cx, cz), std::move(boxes));
        }
    }
    size_t n = out.size();
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        g.hsaOverrides = std::move(out);
    }
    diag::log("HSA overrides: loaded %zu chunk override(s)", n);
}

void saveHsaOverrides() {
    std::unordered_map<std::string, std::vector<HsaBox>> snap;
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        snap = g.hsaOverrides;
    }
    std::vector<CompoundTagVariant> list;
    for (auto const& kv : snap) {
        int dim = 0, cx = 0, cz = 0;
        std::sscanf(kv.first.c_str(), "%d,%d,%d", &dim, &cx, &cz);
        CompoundTag c;
        c["dim"] = CompoundTagVariant(dim);
        c["cx"]  = CompoundTagVariant(cx);
        c["cz"]  = CompoundTagVariant(cz);
        std::vector<CompoundTagVariant> bl;
        for (auto const& b : kv.second) {
            CompoundTag bc;
            bc["x1"]   = CompoundTagVariant(b.x1);
            bc["y1"]   = CompoundTagVariant(b.y1);
            bc["z1"]   = CompoundTagVariant(b.z1);
            bc["x2"]   = CompoundTagVariant(b.x2);
            bc["y2"]   = CompoundTagVariant(b.y2);
            bc["z2"]   = CompoundTagVariant(b.z2);
            bc["type"] = CompoundTagVariant(b.type);
            bl.emplace_back(std::move(bc));
        }
        c["boxes"] = CompoundTagVariant(ListTag(std::move(bl)));
        list.emplace_back(std::move(c));
    }
    CompoundTag root;
    root["overrides"] = CompoundTagVariant(ListTag(std::move(list)));
    std::string err;
    if (!writeFile(hsaEditsFile(), root.toBinaryNbt(true), err)) {
        diag::log("HSA overrides: save failed: %s", err.c_str());
    }
}

// 把覆盖存储写回已加载区块的内存（每约 1 秒调用一次；只在内容不同时写）
void applyHsaOverrides() {
    std::vector<std::pair<std::string, std::vector<HsaBox>>> snap;
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        if (g.hsaOverrides.empty()) return;
        for (auto const& kv : g.hsaOverrides) snap.push_back(kv);
    }
    BlockSource* region = currentServerRegion();
    if (!region) return;
    int const curDim = world().dimId;
    for (auto const& kv : snap) {
        int dim = 0, cx = 0, cz = 0;
        if (std::sscanf(kv.first.c_str(), "%d,%d,%d", &dim, &cx, &cz) != 3) continue;
        if (dim != curDim) continue;
        LevelChunk* chunk = getLoadedChunk(*region, cx, cz);
        if (!chunk) continue;
        std::vector<HsaBox> mem = readHsaMem(chunk);
        if (sameHsaBoxes(mem, kv.second)) continue;
        writeHsaMem(chunk, kv.second);
        diag::log(
            "HSA override applied to chunk (%d,%d) dim=%d: %zu boxes",
            cx,
            cz,
            dim,
            kv.second.size()
        );
    }
}

// 扫描 (cx,cz) 周围 radius 区块内的 HSA（只读 LevelDB）
void scanHsaRange(int cx, int cz, int dim, int radius, std::vector<HsaChunkHit>& out) {
    out.clear();
    auto db = ll::service::getDBStorage();
    if (!db) return;
    for (int dx = -radius; dx <= radius; ++dx) {
        for (int dz = -radius; dz <= radius; ++dz) {
            std::string raw;
            if (!db->loadData(hsaDbKey(cx + dx, cz + dz, dim), raw, DBHelpers::Category::Chunk)) continue;
            std::vector<HsaBox> boxes;
            if (!parseHsaRaw(raw, boxes) || boxes.empty()) continue;
            HsaChunkHit h;
            h.cx    = cx + dx;
            h.cz    = cz + dz;
            h.boxes = static_cast<int>(boxes.size());
            out.push_back(h);
        }
    }
}

// 诊断：列出该区块在 LevelDB 里的所有键后缀（十六进制）与值长度
// 注意：forEachKeyWithPrefix 回调里的 key 是“去掉前缀后的后缀”（如 [dim:4][type:1]）
void dbgListChunkKeys(int cx, int cz, int dim) {
    auto db = ll::service::getDBStorage();
    if (!db) {
        diag::log("HSA dbg keys (%d,%d): no db", cx, cz);
        return;
    }
    std::string prefix;
    appendI32LE(prefix, cx);
    appendI32LE(prefix, cz);
    int         n = 0;
    std::string types;
    db->forEachKeyWithPrefix(
        prefix,
        DBHelpers::Category::Chunk,
        [&](std::string_view k, std::string_view v) {
            ++n;
            if (n <= 24) {
                types += " [len=" + std::to_string(k.size()) + " hex=";
                for (size_t i = 0; i < k.size() && i < 16; ++i) {
                    char b[4];
                    std::snprintf(b, sizeof(b), "%02X", static_cast<unsigned char>(k[i]));
                    types += b;
                }
                types += " vlen=" + std::to_string(v.size()) + "]";
            }
        }
    );
    diag::log("HSA dbg keys (%d,%d) dim=%d: count=%d%s", cx, cz, dim, n, types.c_str());
}

bool stepHsa(Job& job) {
    BlockSource* region = currentServerRegion();
    if (!region) return failJob(job, "单人服务端不可用");
    LevelChunk* chunk = getLoadedChunk(*region, job.cx, job.cz);

    if (job.kind == JobKind::HsaRead) {
        std::vector<HsaBox> dbBoxes;
        bool                keyFound = false;
        size_t              rawLen   = 0;
        bool                dbOk     = hsaReadDb(job.cx, job.cz, job.dim, dbBoxes, keyFound, rawLen);
        std::vector<HsaBox> memBoxes = readHsaMem(chunk);

        std::vector<HsaBox> boxes;
        char const*         source = "无";
        if (dbOk && !dbBoxes.empty()) {
            boxes  = dbBoxes;
            source = "LevelDB";
        } else if (!memBoxes.empty()) {
            boxes  = memBoxes;
            source = "区块内存";
        }
        // 诊断：游戏运行时结构刷新点（CoralFans 读取的 structureSpawnPos()）数量/唯一位置数，用于核对读-写一致性
        size_t runtimeSpawns = 0, runtimeUnique = 0;
        if (chunk) {
            auto const sp = chunk->mLevelChunkVolumeData->structureSpawnPos();
            runtimeSpawns  = sp.size();
            std::set<std::tuple<int, int, int>> uniq;
            for (auto const& p : sp) uniq.emplace(p.x, p.y, p.z);
            runtimeUnique = uniq.size();
        }
        int dupCount = 0;
        for (size_t i = 0; i < boxes.size(); ++i) {
            for (size_t j = 0; j < i; ++j) {
                auto const& a = boxes[i];
                auto const& b = boxes[j];
                if (a.x1 == b.x1 && a.y1 == b.y1 && a.z1 == b.z1 && a.x2 == b.x2 && a.y2 == b.y2 && a.z2 == b.z2
                    && a.type == b.type) {
                    ++dupCount;
                    break;
                }
            }
        }
        diag::log(
            "HSA read (%d,%d) dim=%d: dbKeyFound=%d rawLen=%zu dbOk=%d dbAreas=%zu memAreas=%zu loaded=%d dup=%d runtimeSpawns=%zu runtimeUnique=%zu",
            job.cx,
            job.cz,
            job.dim,
            keyFound ? 1 : 0,
            rawLen,
            dbOk ? 1 : 0,
            dbBoxes.size(),
            memBoxes.size(),
            chunk ? 1 : 0,
            dupCount,
            runtimeSpawns,
            runtimeUnique
        );
        dbgListChunkKeys(job.cx, job.cz, job.dim);

        // 该区块没有 HSA 时，自动扫附近 4 区块并提示有 HSA 的区块坐标
        std::string neighborHint;
        if (boxes.empty()) {
            std::vector<HsaChunkHit> near;
            scanHsaRange(job.cx, job.cz, job.dim, 4, near);
            if (!near.empty()) {
                neighborHint = "；附近 4 区块内发现 " + std::to_string(near.size()) + " 个含 HSA 的区块：";
                for (size_t i = 0; i < near.size() && i < 8; ++i) {
                    neighborHint += " (" + std::to_string(near[i].cx) + "," + std::to_string(near[i].cz) + ")×"
                                  + std::to_string(near[i].boxes);
                }
                neighborHint += "（选中这些区块再读，或点「扫描附近 HSA」）";
            }
        }

        HsaState st;
        st.valid = true;
        st.cx    = job.cx;
        st.cz    = job.cz;
        st.dim   = job.dim;
        st.boxes = boxes;
        {
            std::lock_guard<std::mutex> lock(g.mtx);
            st.generation = ++g.serial;
            g.hsa         = st;
        }
        job.result = "已读取区块 (" + std::to_string(job.cx) + ", " + std::to_string(job.cz) + ") 的 HSA，共 "
                   + std::to_string(boxes.size()) + " 个区域（来源：" + source + "）"
                   + (dupCount > 0 ? "；其中 " + std::to_string(dupCount) + " 个为重复叠加（同一位置重复添加）" : "")
                   + ((dbOk && !dbBoxes.empty())
                          ? "；已实测：游戏仍会读取 LevelDB 的 57 号键用于结构刷怪（区块内存 mSpawningAreas 为空属正常，无需写内存）"
                          : "")
                   + (boxes.empty()
                          ? "；该区块没有 HSA（可用「添加 HSA 区域」或「批量添加整区块 HSA」写入 LevelDB 57 号键；"
                            "实测写 DB 即会让游戏生效）"
                          : "")
                   + neighborHint;
        return true;
    }

    // HsaSave：只写 LevelDB 的 57 号键（与 BedrockMap 完全一致）。
    // 实测 1.26.60 游戏仍会读取该键用于结构刷怪（不读/不写 mSpawningAreas 内存），所以不需要写内存。
    std::vector<HsaBox> boxes = job.hsaBoxes;
    normalizeHsaBoxes(boxes);
    normalizeHsaOrder(boxes); // 保存时同样按位置相邻分组，便于 CoralFans /hsa list 查看重复叠加
    if (boxes.empty()) {
        // 清空：写入 count=0 的负载（保留键；也可以删键，这里写空列表更直观）
        // 注意：游戏对 count=0 等价于没有 HSA
    }
    bool dbOk = hsaWriteDb(job.cx, job.cz, job.dim, boxes);

    // 回读校验
    std::vector<HsaBox> verify;
    bool                keyFound = false;
    size_t              rawLen   = 0;
    bool                readOk   = hsaReadDb(job.cx, job.cz, job.dim, verify, keyFound, rawLen);
    HsaState            st;
    st.valid = true;
    st.cx    = job.cx;
    st.cz    = job.cz;
    st.dim   = job.dim;
    st.boxes = boxes;
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        st.generation = ++g.serial;
        g.hsa         = st;
    }
    diag::log(
        "HSA save (%d,%d) dim=%d: boxes=%zu dbWrite=%d dbVerify=%d dbVerifyAreas=%zu rawLen=%zu",
        job.cx,
        job.cz,
        job.dim,
        boxes.size(),
        dbOk ? 1 : 0,
        readOk ? 1 : 0,
        verify.size(),
        rawLen
    );
    if (!dbOk) return failJob(job, "保存失败：DBStorage 不可用，无法写入 LevelDB 57 号键");

    std::string msg = "已保存 " + std::to_string(boxes.size()) + " 个 HSA 区域到区块 (" + std::to_string(job.cx) + ", "
                    + std::to_string(job.cz) + ")（写入 LevelDB 57 号键，与 BedrockMap 相同格式）；退出重进后生效（或重新加载区块）";
    if (boxes.empty()) msg += "；已清空该区块的 HSA";
    if (readOk && verify.size() != boxes.size()) {
        msg += " ⚠ 回读数量不一致（" + std::to_string(verify.size()) + "）";
    }
    setReloadHint("HSA 已修改（区块 " + std::to_string(job.cx) + ", " + std::to_string(job.cz) + "）：退出重进后生效（或重新加载区块）");
    job.result = msg;
    return true;
}

bool stepHsaScan(Job& job, Clock::time_point deadline) {
    auto db = ll::service::getDBStorage();
    if (!db) return failJob(job, "DBStorage 不可用（可能不是单人世界）");
    BlockSource* region = currentServerRegion();
    int const    side   = job.scanRadius * 2 + 1;
    if (job.scanCount == 0) {
        job.scanHits.clear();
        job.scanCount = 1;
        job.cursor    = 0;
        job.total     = static_cast<size_t>(side) * side;
    }
    while (job.cursor < job.total) {
        size_t idx = job.cursor++;
        int    dx  = static_cast<int>(idx / side) - job.scanRadius;
        int    dz  = static_cast<int>(idx % side) - job.scanRadius;
        int    cx  = job.cx + dx;
        int    cz  = job.cz + dz;
        int    count = 0;
        // ① LevelDB 57 号键（游戏实际读取的来源）
        std::string raw;
        if (db->loadData(hsaDbKey(cx, cz, job.dim), raw, DBHelpers::Category::Chunk)) {
            std::vector<HsaBox> boxes;
            if (parseHsaRaw(raw, boxes)) count = static_cast<int>(boxes.size());
        }
        // ② 已加载区块内存里的 HSA（本次会话新生成的结构，尚未写入 DB）
        if (count == 0 && region) {
            if (LevelChunk* chunk = getLoadedChunk(*region, cx, cz)) {
                count = static_cast<int>(readHsaMem(chunk).size());
            }
        }
        if (count > 0) {
            HsaChunkHit h;
            h.cx    = cx;
            h.cz    = cz;
            h.boxes = count;
            job.scanHits.push_back(h);
        }
        if ((job.cursor & 15) == 0 && Clock::now() >= deadline) return false;
    }
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        g.hsaScan    = job.scanHits;
        g.hsaScanGen = ++g.hsaScanGen;
    }
    std::string msg = "扫描完成：区块 (" + std::to_string(job.cx) + ", " + std::to_string(job.cz) + ") 周围 "
                    + std::to_string(job.scanRadius) + " 区块内共有 " + std::to_string(job.scanHits.size())
                    + " 个区块含 HSA（来源：LevelDB 57 号键 / 区块内存）";
    for (size_t i = 0; i < job.scanHits.size() && i < 8; ++i) {
        msg += " (" + std::to_string(job.scanHits[i].cx) + "," + std::to_string(job.scanHits[i].cz) + ")×"
             + std::to_string(job.scanHits[i].boxes);
    }
    if (job.scanHits.size() > 8) msg += " …";
    if (job.scanHits.empty()) {
        msg += "；该范围没有 HSA（可用「批量添加整区块 HSA」写入 LevelDB 57 号键）";
    }
    job.result = msg;
    diag::log("HSA scan (%d,%d) r=%d: hits=%zu", job.cx, job.cz, job.scanRadius, job.scanHits.size());
    return true;
}

// 批量添加整区块 HSA（仿 BedrockMap 的那批女巫塔 HSA：每个区块一个盒，满区块 X/Z，Y=世界底..该区块地表）
// HSA 批量用的“地表”高度：
// - 主世界：沿用区块高度图（heightmap 是地表上方第一格空气，地表方块在 -1）。
// - 下界：高度图常指向屋顶/越界（128），直接从屋顶下（y=111）扫也可能扫到天花板；
//   改为「以玩家当前高度为准」：从玩家脚下方块所在 Y 向下找第一个非空气方块（与地图扫描一致），
//   玩家站在/飞到哪一层，整区块 HSA 就落在那一层（如站在 y=55 地面 → top=54 → spawnY=55）。
int hsaTopY(LevelChunk* chunk, int lx, int lz, int dim, int yMin, int yMax) {
    if (dim != 1) {
        auto const& hm   = chunk->mHeightmap.get();
        int const   hIdx = lz * 16 + lx;
        int         top  = (hIdx < static_cast<int>(hm.size()) ? static_cast<int>(hm[hIdx].mVal) + yMin - 1 : yMin);
        if (top < yMin) top = yMin;
        if (top > yMax) top = yMax;
        return top;
    }
    auto const& subs     = chunk->mSubChunks.get();
    int const   subCount = static_cast<int>(subs.size());
    // 下界以玩家当前高度为准（与地图扫描一致）
    int const   pY       = static_cast<int>(std::floor(world().playerY));
    int         y        = std::clamp(pY, yMin, yMax - 1);
    int         fallback = -1000000;
    while (y >= yMin) {
        int const r = (y - yMin) >> 4;
        if (r < 0 || r >= subCount || subs[r].isPlaceHolderSubChunk()) {
            int const rr = (r < 0) ? 0 : (r >= subCount ? subCount : r);
            y            = yMin + rr * 16 - 1;
            continue;
        }
        ChunkBlockPos const loc(
            static_cast<uchar>(lx),
            ChunkLocalHeight{static_cast<short>(y - chunk->mMin->y)},
            static_cast<uchar>(lz)
        );
        Block const& b  = chunk->getBlock(loc);
        std::string  nm = b.getTypeName();
        if (nm == "minecraft:air" || nm == "minecraft:client_request_placeholder_block") {
            --y;
            continue;
        }
        if (nm == "minecraft:bedrock") {
            if (fallback == -1000000) fallback = y;
            --y;
            continue;
        }
        return y;
    }
    return fallback != -1000000 ? fallback : yMin;
}

bool stepHsaBatchAdd(Job& job, Clock::time_point deadline) {
    BlockSource* region = currentServerRegion();
    if (!region) return failJob(job, "单人服务端不可用");
    if (job.phase == 0) {
        if (job.x2 < job.x1) std::swap(job.x1, job.x2);
        if (job.z2 < job.z1) std::swap(job.z1, job.z2);
        int cx1 = job.x1 >> 4, cx2 = job.x2 >> 4;
        int cz1 = job.z1 >> 4, cz2 = job.z2 >> 4;
        job.originX  = cx1;
        job.originZ  = cz1;
        job.sx       = cx2 - cx1 + 1;
        job.sz       = cz2 - cz1 + 1;
        job.total    = static_cast<size_t>(job.sx) * job.sz;
        job.cursor      = 0;
        job.placed      = 0;
        job.skipped     = 0;
        job.beSet       = 0;
        job.hsaOldCount = 0;
        job.phase       = 1;
    }
    int const yMin = std::max<int>(region->mMinHeight, -64);
    int const yMax = std::min<int>(region->mMaxHeight, 319);

    while (job.cursor < job.total) {
        size_t idx = job.cursor++;
        int    cx  = job.originX + static_cast<int>(idx / job.sz);
        int    cz  = job.originZ + static_cast<int>(idx % job.sz);
        LevelChunk* chunk = getLoadedChunk(*region, cx, cz);
        if (!chunk) {
            ++job.skipped;
            continue;
        }
        // 刷新点 = 区块中心列（本地 8,8）地表上方一格；盒子以刷新点为中心（Y = spawnY-half .. spawnY+half-1）
        // 注意：高度图值 = 地表上方第一格（空气），所以地表方块在 heightmap-1，刷新点（站立位）= heightmap
        int const   half    = std::clamp(job.hsaHalf, 1, 64);
        int         topCent = hsaTopY(chunk, 8, 8, job.dim, yMin, yMax);
        if (topCent < yMin) topCent = yMin;
        if (topCent > yMax) topCent = yMax;
        int spawnY = std::clamp(topCent + 1, yMin + half, yMax - half + 1);

        HsaBox box;
        box.x1   = cx * 16;
        box.z1   = cz * 16;
        box.x2   = cx * 16 + 15;
        box.z2   = cz * 16 + 15;
        box.y1   = spawnY - half;
        box.y2   = spawnY + half - 1;
        box.type = job.hsaType;

        // 读该区块已有 HSA（来自 LevelDB 57 号键）。
        // 不勾选「重复添加 HSA」(duplicate=false)：先替换（清空）原有 HSA 再添加本次盒子；
        // 勾选 (duplicate=true)：保留原有 HSA，直接原地追加（允许完全相同/重复的盒子叠加）。
        std::vector<HsaBox> existing;
        {
            std::vector<HsaBox> db;
            bool                kf = false;
            size_t              rl = 0;
            if (hsaReadDb(cx, cz, job.dim, db, kf, rl)) existing = db;
        }
        job.hsaOldCount += static_cast<int>(existing.size());
        if (!job.hsaDuplicate) existing.clear();
        existing.push_back(box);
        normalizeHsaOrder(existing);

        // 只写 LevelDB 57 号键（与 BedrockMap 相同；实测游戏会读取该键生效，不需要写 mSpawningAreas 内存）
        hsaWriteDb(cx, cz, job.dim, existing);
        ++job.placed;

        if ((job.cursor & 7) == 0 && Clock::now() >= deadline) return false;
    }
    // 刷新读取列表：若读取列表正显示某区块，重新从 DB 读取其 HSA，避免批量后列表仍是旧数据
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        if (g.hsa.valid && g.hsa.dim == job.dim) {
            std::vector<HsaBox> refreshed;
            bool                kf = false;
            size_t              rl = 0;
            if (hsaReadDb(g.hsa.cx, g.hsa.cz, job.dim, refreshed, kf, rl)) {
                g.hsa.boxes      = std::move(refreshed);
                g.hsa.generation = ++g.serial;
            }
        }
    }
    diag::log(
        "HSA batch add: chunks=%zu added=%d replacedOld=%d skippedUnloaded=%d type=%d half=%d duplicate=%d",
        job.total,
        job.placed,
        job.hsaOldCount,
        job.skipped,
        job.hsaType,
        std::clamp(job.hsaHalf, 1, 64),
        job.hsaDuplicate ? 1 : 0
    );
    job.result = "已为 " + std::to_string(job.placed) + " 个区块添加整区块 HSA（类型 " + std::to_string(job.hsaType)
               + "；刷新点 = 各区块中心列地表上方一格（下界以玩家当前高度为准，取玩家所在层向下最高方块），盒子 Y = 刷新点±" + std::to_string(std::clamp(job.hsaHalf, 1, 64))
               + "）"
               + (job.hsaDuplicate
                      ? "；保留原有 HSA 并原地追加（允许重复叠加；原共 " + std::to_string(job.hsaOldCount) + " 个）"
                      : "；已替换原有 HSA（原共 " + std::to_string(job.hsaOldCount) + " 个）")
               + "；跳过未加载 " + std::to_string(job.skipped)
               + " 个区块；已写入 LevelDB 57 号键；退出重进后生效（或重新加载区块）"
               + (job.skipped > 0 ? "（未加载区块请走近后再批量添加）" : "")
               + (job.dim == 1 && job.hsaType != 1
                      ? "；注意：下界只有类型 1（下界要塞）会生成对应刷怪点，当前类型 " + std::to_string(job.hsaType)
                            + " 通常不会在下界生效"
                      : "");
    if (job.placed > 0) {
        setReloadHint("HSA 已修改（批量）：退出重进后生效（或重新加载区块）");
    }
    return true;
}

// 快捷添加 HSA：扫描选区每列的可见顶面方块（与地图同层：主世界=高度图地表；下界=从玩家所在层向下第一个可见方块），
// 若顶面方块 Name == target，则在其上方添加 HSA 刷新点（Y 偏移 yOff，盒子以刷新点为中心 ± half）。
// 只修改匹配到目标方块的区块；duplicate=false 先替换这些区块原有 HSA，true 保留并原地追加（允许重复叠加）。
bool stepHsaBlockAdd(Job& job, Clock::time_point deadline) {
    BlockSource* region = currentServerRegion();
    if (!region) return failJob(job, "单人服务端不可用");
    int const yMin = std::max<int>(region->mMinHeight, -64);
    int const yMax = std::min<int>(region->mMaxHeight, 319);
    if (job.phase == 0) {
        if (job.x2 < job.x1) std::swap(job.x1, job.x2);
        if (job.z2 < job.z1) std::swap(job.z1, job.z2);
        int const cx1 = job.x1 >> 4, cx2 = job.x2 >> 4;
        int const cz1 = job.z1 >> 4, cz2 = job.z2 >> 4;
        job.originX    = cx1;
        job.originZ    = cz1;
        job.sx         = cx2 - cx1 + 1;
        job.sz         = cz2 - cz1 + 1;
        job.total      = static_cast<size_t>(job.sx) * job.sz;
        job.cursor     = 0;
        job.placed     = 0;
        job.skipped    = 0;
        job.beSet      = 0;
        job.groupCount = 0;
        job.hsaOldCount = 0;
        job.phase      = 1;
    }
    int const   half    = std::clamp(job.hsaHalf, 1, 64);
    int const   yOff    = std::clamp(job.hsaYOff, -64, 64);
    int const   pY      = static_cast<int>(std::floor(world().playerY));
    int const   startY  = std::clamp(pY, yMin, yMax - 1);
    bool const  nether  = (job.dim == 1);
    std::string const target = job.name;

    while (job.cursor < job.total) {
        size_t idx = job.cursor++;
        int const cx = job.originX + static_cast<int>(idx / job.sz);
        int const cz = job.originZ + static_cast<int>(idx % job.sz);
        LevelChunk* chunk = getLoadedChunk(*region, cx, cz);
        if (!chunk) {
            ++job.skipped;
            continue;
        }
        int const xa = std::max(job.x1, cx * 16), xb = std::min(job.x2, cx * 16 + 15);
        int const za = std::max(job.z1, cz * 16), zb = std::min(job.z2, cz * 16 + 15);
        auto const& hm       = chunk->mHeightmap.get();
        auto const& subs     = chunk->mSubChunks.get();
        int const   subCount = static_cast<int>(subs.size());
        std::vector<HsaBox> newBoxes;
        for (int x = xa; x <= xb; ++x) {
            for (int z = za; z <= zb; ++z) {
                int const lx = x & 15, lz = z & 15;
                int         topY = -1000000;
                std::string nm;
                if (!nether) {
                    int const hIdx = lz * 16 + lx;
                    int       top  = (hIdx < static_cast<int>(hm.size()) ? static_cast<int>(hm[hIdx].mVal) + yMin - 1 : yMin);
                    top            = std::clamp(top, yMin, yMax);
                    ChunkBlockPos const loc(
                        static_cast<uchar>(lx),
                        ChunkLocalHeight{static_cast<short>(top - chunk->mMin->y)},
                        static_cast<uchar>(lz)
                    );
                    nm   = chunk->getBlock(loc).getTypeName();
                    topY = top;
                } else {
                    int y = startY;
                    while (y >= yMin) {
                        int const r = (y - yMin) >> 4;
                        if (r < 0 || r >= subCount || subs[r].isPlaceHolderSubChunk()) {
                            int const rr = (r < 0) ? 0 : (r >= subCount ? subCount : r);
                            y            = yMin + rr * 16 - 1;
                            continue;
                        }
                        ChunkBlockPos const loc(
                            static_cast<uchar>(lx),
                            ChunkLocalHeight{static_cast<short>(y - chunk->mMin->y)},
                            static_cast<uchar>(lz)
                        );
                        Block const&      b = chunk->getBlock(loc);
                        std::string const n = b.getTypeName();
                        if (n == "minecraft:air" || n == "minecraft:client_request_placeholder_block") {
                            --y;
                            continue;
                        }
                        nm   = n;
                        topY = y;
                        break;
                    }
                }
                if (nm != target || topY < yMin) continue;
                int const spawnY = std::clamp(topY + yOff, yMin + half, yMax - half + 1);
                HsaBox    b{};
                b.x1   = x - half;
                b.x2   = x + half - 1;
                b.z1   = z - half;
                b.z2   = z + half - 1;
                b.y1   = spawnY - half;
                b.y2   = spawnY + half - 1;
                b.type = job.hsaType;
                newBoxes.push_back(b);
                if (newBoxes.size() > 4096) {
                    return failJob(job, "选区过大：匹配到超过 4096 个方块，请缩小选区后再试");
                }
            }
        }
        if (newBoxes.empty()) continue;
        std::vector<HsaBox> existing;
        {
            std::vector<HsaBox> db;
            bool                kf = false;
            size_t              rl = 0;
            if (hsaReadDb(cx, cz, job.dim, db, kf, rl)) existing = db;
        }
        job.hsaOldCount += static_cast<int>(existing.size());
        if (!job.hsaDuplicate) existing.clear();
        for (auto const& b : newBoxes) existing.push_back(b);
        normalizeHsaOrder(existing);
        hsaWriteDb(cx, cz, job.dim, existing);
        job.placed += static_cast<int>(newBoxes.size());
        ++job.groupCount;
        if ((job.cursor & 3) == 0 && Clock::now() >= deadline) return false;
    }
    // 刷新读取列表（若正显示本维度某区块）
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        if (g.hsa.valid && g.hsa.dim == job.dim) {
            std::vector<HsaBox> refreshed;
            bool                kf = false;
            size_t              rl = 0;
            if (hsaReadDb(g.hsa.cx, g.hsa.cz, job.dim, refreshed, kf, rl)) {
                g.hsa.boxes      = std::move(refreshed);
                g.hsa.generation = ++g.serial;
            }
        }
    }
    diag::log(
        "HSA blockAdd rect=(%d,%d)-(%d,%d) target=%s matched=%d chunks=%d old=%d duplicate=%d skippedUnloaded=%d type=%d half=%d yOff=%d",
        job.x1, job.z1, job.x2, job.z2, target.c_str(), job.placed, job.groupCount, job.hsaOldCount,
        job.hsaDuplicate ? 1 : 0, job.skipped, job.hsaType, half, yOff
    );
    job.result = "快捷添加 HSA：选区 (" + std::to_string(job.x1) + ", " + std::to_string(job.z1) + ")-(" + std::to_string(job.x2)
               + ", " + std::to_string(job.z2) + ") 内顶面为「" + target + "」的列共 " + std::to_string(job.placed)
               + " 个 → 已添加 " + std::to_string(job.placed) + " 个刷新点（类型 " + std::to_string(job.hsaType)
               + "；刷新点 = 该方块上方 Y偏移 " + std::to_string(yOff) + " 格；盒子边长 " + std::to_string(half * 2)
               + "）；涉及 " + std::to_string(job.groupCount) + " 个区块"
               + (job.hsaDuplicate ? "；保留原有 HSA 并原地追加（允许重复叠加；原共 " + std::to_string(job.hsaOldCount) + " 个）"
                                   : "；已替换匹配到方块的区块原有 HSA（原共 " + std::to_string(job.hsaOldCount) + " 个）；未匹配到目标方块的区块原有 HSA 不动")
               + "；重复盒子已按位置相邻分组写入；跳过未加载 " + std::to_string(job.skipped)
               + " 个区块；已写入 LevelDB 57 号键；退出重进后生效（或重新加载区块）"
               + (job.dim == 1 && job.hsaType != 1
                      ? "；注意：下界只有类型 1（下界要塞）会生成对应刷怪点，当前类型 " + std::to_string(job.hsaType) + " 通常不会在下界生效"
                      : "");
    if (job.placed > 0) {
        setReloadHint("HSA 已修改（快捷添加 " + std::to_string(job.placed) + " 个刷新点）：退出重进后生效（或重新加载区块）");
    }
    return true;
}

// 在选中方块处新增 HSA：刷新点 = 选中方块上方 yOff 格（默认 +1，即方块顶面西北角）。
// 盒子以刷新点为中心（边长 2*half 的立方体）。游戏按“盒子中心 X/Z 列、盒子 Y 范围内最高的可生成位置”取刷新点，
// 因此盒子 Y 必须包含刷新点上方至少 2 格（这里以刷新点为中心 ±half，half>=2 自动满足）。
bool stepHsaAddAt(Job& job) {
    BlockSource* region = currentServerRegion();
    int const    half   = std::clamp(job.hsaHalf, 1, 64);
    int const    yOff   = std::clamp(job.hsaYOff, -64, 64);
    int const    yMin   = region ? std::max<int>(region->mMinHeight, -64) : -64;
    int const    yMax   = region ? std::min<int>(region->mMaxHeight, 319) : 319;

    int const spawnX = job.x1;
    int const spawnZ = job.z1;
    int const spawnY = std::clamp(job.y1 + yOff, yMin + half, yMax - half + 1);
    int const cx     = spawnX >> 4;
    int const cz     = spawnZ >> 4;

    HsaBox box;
    box.x1   = spawnX - half;
    box.x2   = spawnX + half - 1;
    box.z1   = spawnZ - half;
    box.z2   = spawnZ + half - 1;
    box.y1   = spawnY - half;
    box.y2   = spawnY + half - 1;
    box.type = job.hsaType;

    // 读该区块已有 HSA（LevelDB）。
    // 不勾选「重复添加 HSA」(duplicate=false)：先替换（清空）原有 HSA 再添加本次盒子；
    // 勾选 (duplicate=true)：保留原有 HSA，直接原地追加（允许完全相同/重复的盒子叠加）。
    std::vector<HsaBox> existing;
    {
        std::vector<HsaBox> db;
        bool                kf = false;
        size_t              rl = 0;
        if (hsaReadDb(cx, cz, job.dim, db, kf, rl)) existing = db;
    }
    int const oldCount = static_cast<int>(existing.size());
    job.hsaOldCount    = oldCount;
    if (!job.hsaDuplicate) existing.clear();
    existing.push_back(box);
    normalizeHsaOrder(existing);

    bool dbOk = hsaWriteDb(cx, cz, job.dim, existing);
    if (!dbOk) return failJob(job, "写入 LevelDB 57 号键失败（DBStorage 不可用）");

    HsaState st;
    st.valid = true;
    st.cx    = cx;
    st.cz    = cz;
    st.dim   = job.dim;
    st.boxes = existing;
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        st.generation = ++g.serial;
        g.hsa         = st;
    }
    diag::log(
        "HSA addAt block=(%d,%d,%d) spawn=(%d,%d,%d) chunk=(%d,%d) dim=%d: half=%d yOff=%d box=(%d,%d,%d)-(%d,%d,%d) type=%d boxes=%zu old=%d duplicate=%d",
        job.x1,
        job.y1,
        job.z1,
        spawnX,
        spawnY,
        spawnZ,
        cx,
        cz,
        job.dim,
        half,
        yOff,
        box.x1,
        box.y1,
        box.z1,
        box.x2,
        box.y2,
        box.z2,
        box.type,
        existing.size(),
        oldCount,
        job.hsaDuplicate ? 1 : 0
    );
    job.result = "已在选中方块 (" + std::to_string(job.x1) + ", " + std::to_string(job.y1) + ", " + std::to_string(job.z1)
               + ") 处新增 HSA"
               + (job.hsaDuplicate
                      ? "（保留原有 " + std::to_string(oldCount) + " 个并原地追加，允许重复叠加）"
                      : "（已替换该区块原有 " + std::to_string(oldCount) + " 个 HSA）")
               + "：刷新点 = (" + std::to_string(spawnX) + ", " + std::to_string(spawnY) + ", " + std::to_string(spawnZ)
               + ")（方块顶面西北角，Y 偏移 " + std::to_string(yOff) + "）；盒子 " + std::to_string(half * 2) + "×"
               + std::to_string(half * 2) + "×" + std::to_string(half * 2) + "（X " + std::to_string(box.x1) + ".."
               + std::to_string(box.x2) + "，Y " + std::to_string(box.y1) + ".." + std::to_string(box.y2) + "，Z "
               + std::to_string(box.z1) + ".." + std::to_string(box.z2) + "，类型 " + std::to_string(box.type) + "）；区块 ("
               + std::to_string(cx) + ", " + std::to_string(cz) + ") 现有 " + std::to_string(existing.size())
               + " 个盒子；已写入 LevelDB 57 号键；退出重进后生效（或重新加载区块）"
               + (job.dim == 1 && job.hsaType != 1
                      ? "；注意：下界只有类型 1（下界要塞）会生成对应刷怪点，当前类型 " + std::to_string(job.hsaType)
                            + " 通常不会在下界生效"
                      : "");
    setReloadHint("HSA 已修改（新增 1 个刷新点）：退出重进后生效（或重新加载区块）");
    return true;
}

// 多点批量新增 HSA 刷怪点：对每个选中方块生成一个以“方块上方 yOff 格”为中心的盒子，
// 按区块分组读-追加-写 LevelDB 57 号键（同一区块的多个点会合并成多个盒子）。
bool stepHsaAddAtMany(Job& job, Clock::time_point deadline) {
    BlockSource* region = currentServerRegion();
    int const    half   = std::clamp(job.hsaHalf, 1, 64);
    int const    yOff   = std::clamp(job.hsaYOff, -64, 64);
    int const    yMin   = region ? std::max<int>(region->mMinHeight, -64) : -64;
    int const    yMax   = region ? std::min<int>(region->mMaxHeight, 319) : 319;

    if (job.phase == 0) {
        // 按区块分组排序，保证同一区块的点相邻
        std::sort(job.points.begin(), job.points.end(), [](HsaPoint const& a, HsaPoint const& b) {
            int ax = a.x >> 4, az = a.z >> 4, bx = b.x >> 4, bz = b.z >> 4;
            if (ax != bx) return ax < bx;
            if (az != bz) return az < bz;
            if (a.x != b.x) return a.x < b.x;
            return a.z < b.z;
        });
        job.phase       = 1;
        job.cursor      = 0;
        job.placed      = 0;
        job.beSet       = 0;
        job.hsaOldCount = 0;
        job.groupCount  = 0;
        job.hsaBoxes.clear();
        job.cx = 0;
        job.cz = 0;
        job.originX = 0x7fffffff; // 哨兵：当前无分组
        job.originZ = 0;
    }

    while (job.cursor < job.points.size()) {
        HsaPoint const p  = job.points[job.cursor];
        int const      cx = p.x >> 4;
        int const      cz = p.z >> 4;
        if (cx != job.originX || cz != job.originZ) {
            // 切到下一个区块：先写回上一个区块，再读新块已有 HSA
            if (job.originX != 0x7fffffff) {
                normalizeHsaOrder(job.hsaBoxes);
                hsaWriteDb(job.originX, job.originZ, job.dim, job.hsaBoxes);
            }
            job.originX = cx;
            job.originZ = cz;
            job.hsaBoxes.clear();
            {
                bool   kf = false;
                size_t rl = 0;
                hsaReadDb(cx, cz, job.dim, job.hsaBoxes, kf, rl);
            }
            job.hsaOldCount += static_cast<int>(job.hsaBoxes.size());
            // 不勾选「重复添加 HSA」：替换（清空）该区块原有 HSA；勾选：保留原有并原地追加（允许重复叠加）
            if (!job.hsaDuplicate) job.hsaBoxes.clear();
            ++job.groupCount;
        }
        int const spawnY = std::clamp(p.y + yOff, yMin + half, yMax - half + 1);
        HsaBox    box;
        box.x1   = p.x - half;
        box.x2   = p.x + half - 1;
        box.z1   = p.z - half;
        box.z2   = p.z + half - 1;
        box.y1   = spawnY - half;
        box.y2   = spawnY + half - 1;
        box.type = job.hsaType;
        // 勾选「重复添加 HSA」时直接追加（允许重复叠加）；不勾选时该区块已在切换区块时清空（替换）
        job.hsaBoxes.push_back(box);
        ++job.placed;
        ++job.cursor;
        if ((job.cursor & 7) == 0 && Clock::now() >= deadline) return false;
    }
    // 写回最后一个区块
    if (job.originX != 0x7fffffff) {
        normalizeHsaOrder(job.hsaBoxes);
        hsaWriteDb(job.originX, job.originZ, job.dim, job.hsaBoxes);
    }
    // 刷新读取列表：若读取列表正显示某区块，重新从 DB 读取其 HSA，避免批量后列表仍是旧数据
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        if (g.hsa.valid && g.hsa.dim == job.dim) {
            std::vector<HsaBox> refreshed;
            bool                kf = false;
            size_t              rl = 0;
            if (hsaReadDb(g.hsa.cx, g.hsa.cz, job.dim, refreshed, kf, rl)) {
                g.hsa.boxes      = std::move(refreshed);
                g.hsa.generation = ++g.serial;
            }
        }
    }
    diag::log(
        "HSA addAtMany: points=%zu chunks=%d added=%d replacedOld=%d type=%d half=%d yOff=%d duplicate=%d",
        job.points.size(),
        job.groupCount,
        job.placed,
        job.hsaOldCount,
        job.hsaType,
        half,
        yOff,
        job.hsaDuplicate ? 1 : 0
    );
    job.result = "已为多选的 " + std::to_string(job.points.size()) + " 个方块位置添加 HSA 刷怪点（类型 "
               + std::to_string(job.hsaType) + "；刷新点 = 各方块上方 " + std::to_string(yOff) + " 格，盒子边长 "
               + std::to_string(half * 2) + " 以刷新点为中心）；涉及 " + std::to_string(job.groupCount) + " 个区块，新增 "
               + std::to_string(job.placed) + " 个盒子"
               + (job.hsaDuplicate
                      ? "（保留原有 HSA 并原地追加，允许重复叠加；原共 " + std::to_string(job.hsaOldCount) + " 个）"
                      : "（已替换各区块原有 HSA，原共 " + std::to_string(job.hsaOldCount) + " 个）")
               + "；已写入 LevelDB 57 号键；退出重进后生效（或重新加载区块）"
               + (job.dim == 1 && job.hsaType != 1
                      ? "；注意：下界只有类型 1（下界要塞）会生成对应刷怪点，当前类型 " + std::to_string(job.hsaType)
                            + " 通常不会在下界生效"
                      : "");
    if (job.placed > 0) {
        setReloadHint("HSA 已修改（批量 " + std::to_string(job.placed) + " 个刷新点）：退出重进后生效（或重新加载区块）");
    }
    return true;
}

// ---------------------------------------------------------------------------
// 群系（服务端线程）
// ---------------------------------------------------------------------------

std::string stripBiomePrefix(std::string const& name) {
    constexpr char const* prefix = "minecraft:";
    constexpr size_t       plen   = 10;
    if (name.size() > plen && name.compare(0, plen, prefix) == 0) return name.substr(plen);
    return name;
}

// 群系中文译名：参照 MCWiki「生物群系/ID/基岩版」（zh.minecraft.wiki/w/生物群系/ID/基岩版）。
// 键 = 游戏内去掉 minecraft: 前缀的英文 ID；未知/新增群系回退为英文原名。
std::unordered_map<std::string, char const*> const& biomeZhTable() {
    static std::unordered_map<std::string, char const*> const kTable = {
        {"ocean", "海洋"},
        {"plains", "平原"},
        {"desert", "沙漠"},
        {"extreme_hills", "风袭丘陵"},
        {"forest", "森林"},
        {"taiga", "针叶林"},
        {"swampland", "沼泽"},
        {"river", "河流"},
        {"hell", "下界荒地"},
        {"the_end", "末地"},
        {"legacy_frozen_ocean", "冻洋（旧版）"},
        {"frozen_river", "冻河"},
        {"ice_plains", "雪原"},
        {"ice_mountains", "雪山"},
        {"mushroom_island", "蘑菇岛"},
        {"mushroom_island_shore", "蘑菇岛岸"},
        {"beach", "沙滩"},
        {"desert_hills", "沙漠丘陵"},
        {"forest_hills", "繁茂的丘陵"},
        {"taiga_hills", "针叶林丘陵"},
        {"extreme_hills_edge", "山地边缘"},
        {"jungle", "丛林"},
        {"jungle_hills", "丛林丘陵"},
        {"jungle_edge", "稀疏丛林"},
        {"deep_ocean", "深海"},
        {"stone_beach", "石岸"},
        {"cold_beach", "积雪沙滩"},
        {"birch_forest", "桦木森林"},
        {"birch_forest_hills", "桦木森林丘陵"},
        {"roofed_forest", "黑森林"},
        {"cold_taiga", "积雪针叶林"},
        {"cold_taiga_hills", "积雪的针叶林丘陵"},
        {"mega_taiga", "原始松木针叶林"},
        {"mega_taiga_hills", "巨型针叶林丘陵"},
        {"extreme_hills_plus_trees", "风袭森林"},
        {"savanna", "热带草原"},
        {"savanna_plateau", "热带高原"},
        {"mesa", "恶地"},
        {"mesa_plateau_stone", "疏林恶地"},
        {"mesa_plateau", "恶地高原"},
        {"warm_ocean", "暖水海洋"},
        {"deep_warm_ocean", "暖水深海"},
        {"lukewarm_ocean", "温水海洋"},
        {"deep_lukewarm_ocean", "温水深海"},
        {"cold_ocean", "冷水海洋"},
        {"deep_cold_ocean", "冷水深海"},
        {"frozen_ocean", "冻洋"},
        {"deep_frozen_ocean", "冰冻深海"},
        {"bamboo_jungle", "竹林"},
        {"bamboo_jungle_hills", "竹林丘陵"},
        {"sunflower_plains", "向日葵平原"},
        {"desert_mutated", "沙漠湖泊"},
        {"extreme_hills_mutated", "风袭沙砾丘陵"},
        {"flower_forest", "繁花森林"},
        {"taiga_mutated", "针叶林山地"},
        {"swampland_mutated", "沼泽丘陵"},
        {"ice_plains_spikes", "冰刺之地"},
        {"jungle_mutated", "丛林变种"},
        {"jungle_edge_mutated", "丛林边缘变种"},
        {"birch_forest_mutated", "原始桦木森林"},
        {"birch_forest_hills_mutated", "高大桦木丘陵"},
        {"roofed_forest_mutated", "黑森林丘陵"},
        {"cold_taiga_mutated", "积雪的针叶林山地"},
        {"redwood_taiga_mutated", "原始云杉针叶林"},
        {"redwood_taiga_hills_mutated", "巨型云杉针叶林丘陵"},
        {"extreme_hills_plus_trees_mutated", "沙砾山地+"},
        {"savanna_mutated", "风袭热带草原"},
        {"savanna_plateau_mutated", "破碎的热带高原"},
        {"mesa_bryce", "风蚀恶地"},
        {"mesa_plateau_stone_mutated", "繁茂的恶地高原变种"},
        {"mesa_plateau_mutated", "恶地高原变种"},
        {"soulsand_valley", "灵魂沙峡谷"},
        {"crimson_forest", "绯红森林"},
        {"warped_forest", "诡异森林"},
        {"basalt_deltas", "玄武岩三角洲"},
        {"jagged_peaks", "尖峭山峰"},
        {"frozen_peaks", "冰封山峰"},
        {"snowy_slopes", "积雪山坡"},
        {"grove", "雪林"},
        {"meadow", "草甸"},
        {"lush_caves", "繁茂洞穴"},
        {"dripstone_caves", "溶洞"},
        {"stony_peaks", "裸岩山峰"},
        {"deep_dark", "深暗之域"},
        {"mangrove_swamp", "红树林沼泽"},
        {"cherry_grove", "樱花树林"},
        {"pale_garden", "苍白之园"},
        {"sulfur_caves", "硫黄洞穴"},
        {"dappled_forest", "斑驳森林"},
        {"ice_caves", "冰封洞穴"},
        {"biome_50", "未使用群系"},
    };
    return kTable;
}


Biome const* findBiomeById(BiomeRegistry& reg, int id) {
    auto& map = reg.mBiomesByName.get();
    for (auto const& kv : map) {
        Biome* b = kv.second.get();
        if (b && static_cast<int>(b->mId.get().mValue) == id) return b;
    }
    return nullptr;
}

void ensureBiomeList(BiomeRegistry& reg) {
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        if (g.biomesLoaded) return;
    }
    std::vector<BiomeInfo> list;
    list.reserve(256);
    auto& map = reg.mBiomesByName.get();
    for (auto const& kv : map) {
        Biome* b = kv.second.get();
        if (!b) continue;
        BiomeInfo info;
        info.id   = static_cast<int>(b->mId.get().mValue);
        info.name = stripBiomePrefix(b->mHash.get().mStr);
        if (info.name.empty()) info.name = "biome_" + std::to_string(info.id);
        info.zh = biomeZhName(info.name);
        int      argb = BiomeColorSampling::getMapGrassColor(*b, BlockPos(0, 64, 0));
        uint32_t r    = static_cast<uint32_t>((argb >> 16) & 0xFF);
        uint32_t g2   = static_cast<uint32_t>((argb >> 8) & 0xFF);
        uint32_t bb   = static_cast<uint32_t>(argb & 0xFF);
        info.color    = r | (g2 << 8) | (bb << 16) | (255u << 24);
        bool dup = false;
        for (auto const& e : list) {
            if (e.id == info.id) {
                dup = true;
                break;
            }
        }
        if (!dup) list.push_back(std::move(info));
    }
    std::sort(list.begin(), list.end(), [](BiomeInfo const& a, BiomeInfo const& b) { return a.id < b.id; });
    size_t n = list.size();
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        g.biomes       = std::move(list);
        g.biomesLoaded = true;
    }
    diag::log("Biome list: loaded %zu biomes", n);
}

namespace {

constexpr int kBiomeNone = 255;

// 解析一个 3D 群系子区块（16×16×16），向 layers 追加 16 层（每层 256 项，索引 = z*16+x）
bool decodeBiomeSubChunk(std::string const& payload, size_t& pos, std::vector<std::vector<int>>& layers) {
    if (pos >= payload.size()) return false;
    uint8_t head = static_cast<uint8_t>(payload[pos++]);
    if (head == 0xFF) {
        for (int y = 0; y < 16; ++y) layers.push_back(std::vector<int>(256, kBiomeNone));
        return true;
    }
    int              bits = head >> 1;
    std::vector<int> palette;
    std::vector<int> values(4096, kBiomeNone);
    if (bits == 0) {
        if (pos + 4 > payload.size()) return false;
        palette.push_back(readI32LE(payload, pos));
        pos += 4;
        for (int i = 0; i < 4096; ++i) values[i] = palette[0];
    } else {
        if (bits > 8) return false;
        int const bpw       = 32 / bits;
        int const wordCount = (4096 + bpw - 1) / bpw;
        if (pos + static_cast<size_t>(wordCount) * 4 > payload.size()) return false;
        std::vector<int> index(4096, 0);
        int              position = 0;
        for (int w = 0; w < wordCount; ++w) {
            uint32_t word = static_cast<uint32_t>(readI32LE(payload, pos + static_cast<size_t>(w) * 4));
            for (int k = 0; k < bpw && position < 4096; ++k) {
                index[position] = static_cast<int>((word >> ((position % bpw) * bits)) & ((1u << bits) - 1u));
                ++position;
            }
        }
        pos += static_cast<size_t>(wordCount) * 4;
        if (pos + 4 > payload.size()) return false;
        int palLen = readI32LE(payload, pos);
        pos += 4;
        if (palLen < 0 || palLen > 1024 || pos + static_cast<size_t>(palLen) * 4 > payload.size()) return false;
        palette.resize(palLen);
        for (int i = 0; i < palLen; ++i) {
            palette[i] = readI32LE(payload, pos);
            pos += 4;
        }
        for (int i = 0; i < 4096; ++i) {
            int pi    = index[i];
            values[i] = (pi >= 0 && pi < palLen) ? palette[pi] : kBiomeNone;
        }
    }
    for (int y = 0; y < 16; ++y) {
        std::vector<int> layer(256, kBiomeNone);
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) layer[z * 16 + x] = values[x * 256 + z * 16 + y];
        }
        layers.push_back(std::move(layer));
    }
    return true;
}

void encodeBiomeSubChunk(std::string& out, std::vector<std::vector<int>> const& layers, int layerBase) {
    std::vector<int> values(4096, kBiomeNone);
    for (int y = 0; y < 16; ++y) {
        auto const& layer = layers[layerBase + y];
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) values[x * 256 + z * 16 + y] = layer[z * 16 + x];
        }
    }
    std::vector<int> palette;
    std::vector<int> index(4096, 0);
    for (int i = 0; i < 4096; ++i) {
        int v  = values[i];
        int pi = -1;
        for (size_t k = 0; k < palette.size(); ++k) {
            if (palette[k] == v) {
                pi = static_cast<int>(k);
                break;
            }
        }
        if (pi < 0) {
            pi = static_cast<int>(palette.size());
            palette.push_back(v);
        }
        index[i] = pi;
    }
    if (palette.empty() || (palette.size() == 1 && palette[0] == kBiomeNone)) {
        out.push_back(static_cast<char>(0xFF));
        return;
    }
    if (palette.size() == 1) {
        // 实测游戏写入单个调色板时头字节为 0x01（bits=0，低位恒为 1）
        out.push_back(1);
        appendI32LE(out, palette[0]);
        return;
    }
    int bits = 1;
    while ((1 << bits) < static_cast<int>(palette.size())) ++bits;
    // 实测游戏的头字节 = (bits << 1) | 1（3=2 色, 5=4 色, 7=8 色…）
    out.push_back(static_cast<char>((bits << 1) | 1));
    int const bpw = 32 / bits;
    for (int word = 0; word * bpw < 4096; ++word) {
        uint32_t packed = 0;
        for (int s = 0; s < bpw; ++s) {
            int pos = word * bpw + s;
            if (pos >= 4096) break;
            packed |= static_cast<uint32_t>(index[pos]) << (s * bits);
        }
        appendI32LE(out, static_cast<int32_t>(packed));
    }
    appendI32LE(out, static_cast<int32_t>(palette.size()));
    for (int v : palette) appendI32LE(out, v);
}

bool decodeData3dBiomes(std::string const& payload, std::vector<std::vector<int>>& layers) {
    if (payload.size() < 512) return false;
    size_t pos = 512;
    while (pos < payload.size()) {
        if (!decodeBiomeSubChunk(payload, pos, layers)) return false;
    }
    return !layers.empty();
}

bool encodeData3dBiomes(
    std::string const&                     origPayload,
    std::vector<std::vector<int>> const&   layers,
    std::string&                           out
) {
    if (origPayload.size() < 512 || layers.empty() || layers.size() % 16 != 0) return false;
    out.clear();
    out.reserve(512 + layers.size() * 8);
    out.append(origPayload, 0, 512); // 高度图原样保留
    for (size_t base = 0; base < layers.size(); base += 16) {
        encodeBiomeSubChunk(out, layers, static_cast<int>(base));
    }
    return true;
}

// ---- 内存群系 → Data3D 序列化（新生成 / 尚未存盘区块也能立即写回 LevelDB）----
// serializeBiomes() 输出的群系字节与游戏自己保存 Data3D 时一致（实测 26.51：新生成区块被游戏保存后的
// payload = 512 字节高度图 + 同一段群系字节）；这里只捕获 writeByte / writeBytes / writeInt 等调用。
class BiomeBytesOut : public ::IDataOutput {
public:
    std::string buf;
    void writeString(::std::string_view v) override { writeLongString(v); }
    void writeLongString(::std::string_view v) override {
        writeInt(static_cast<int>(v.size()));
        buf.append(v.data(), v.size());
    }
    void writeFloat(float v) override { buf.append(reinterpret_cast<char const*>(&v), 4); }
    void writeDouble(double v) override { buf.append(reinterpret_cast<char const*>(&v), 8); }
    void writeByte(char v) override { buf.push_back(v); }
    void writeShort(short v) override { buf.append(reinterpret_cast<char const*>(&v), 2); }
    void writeInt(int v) override { buf.append(reinterpret_cast<char const*>(&v), 4); }
    void writeLongLong(int64 v) override { buf.append(reinterpret_cast<char const*>(&v), 8); }
    void writeBytes(void const* data, uint64 bytes) override {
        buf.append(static_cast<char const*>(data), static_cast<size_t>(bytes));
    }
};

// 把 Data3D payload 中选中的列改成 targetId（整列所有 Y 层），自检后返回是否成功。
// 关键：空子区块（0xFF，解码为 255=kBiomeNone）一旦被写入选中列，其余列不能保留 255——
// 实测游戏加载器不接受“调色板里混有 255”的 Data3D（会把整个区块群系回退成默认沙漠）。
// 因此每列取原数据里最高的非空群系作为回退值（整列都空则用目标群系），把 255 填成真实群系。
bool applyTargetToData3d(std::string const& inPayload, uint8_t const* selectedCols, int targetId, std::string& out) {
    if (inPayload.size() < 512) return false;
    std::vector<std::vector<int>> layers;
    if (!decodeData3dBiomes(inPayload, layers) || layers.empty()) return false;
    bool anySel = false;
    for (int i = 0; i < 256; ++i) {
        if (selectedCols[i]) {
            anySel = true;
            break;
        }
    }
    if (!anySel) return false;
    std::array<int, 256> fallback{};
    for (int i = 0; i < 256; ++i) {
        int f = targetId;
        for (int y = static_cast<int>(layers.size()) - 1; y >= 0; --y) {
            if (layers[y][i] != kBiomeNone) {
                f = layers[y][i];
                break;
            }
        }
        fallback[i] = f;
    }
    for (auto& layer : layers) {
        for (int i = 0; i < 256; ++i) {
            if (selectedCols[i]) layer[i] = targetId;
            else if (layer[i] == kBiomeNone) layer[i] = fallback[i];
        }
    }
    if (!encodeData3dBiomes(inPayload, layers, out)) return false;
    std::vector<std::vector<int>> verify;
    if (!decodeData3dBiomes(out, verify) || verify.size() != layers.size()) return false;
    for (size_t y = 0; y < layers.size(); ++y) {
        for (int i = 0; i < 256; ++i) {
            if (verify[y][i] != layers[y][i]) return false;
        }
    }
    return true;
}

// 用已加载区块当前内存里的群系生成完整 Data3D payload：512 字节高度图 + serializeBiomes()。
// 仅 3D 群系区块（现代世界）；2D 旧区块返回 false（仍走 Data2D 的直接改写）。
bool buildLiveData3d(LevelChunk& chunk, int cx, int cz, int dim, std::string& payload) {
    if (!chunk.mUse3DBiomeMaps) return false;
    BiomeBytesOut out;
    chunk.serializeBiomes(out);
    if (out.buf.empty()) return false;
    payload.clear();
    std::string raw3d;
    auto const  db = ll::service::getDBStorage();
    if (db && db->loadData(chunkDbKey(cx, cz, dim, 43), raw3d, DBHelpers::Category::Chunk) && raw3d.size() >= 512) {
        payload.assign(raw3d, 0, 512); // 已有高度图原样保留
    } else {
        payload.assign(reinterpret_cast<char const*>(chunk.mHeightmap.get().data()), 512); // 新区块：用区块自身高度图
    }
    payload += out.buf;
    return true;
}

// 检查/确保区块被游戏完整存盘后再写群系键。
// 根因 5（2026-12-26 实测，26.60 用户 witch 世界）：新生成、尚未被游戏存过盘的区块没有版本键 44；只补写 43/44
// 会让游戏重进时把该区块当成“已存盘但方块数据为空”→ 整块方块消失（群系 / HSA 反而生效）。
// 正确做法：44 缺失时先让游戏自己完整存盘（saveLiveChunk：方块 + Data3D + 版本键 44 + 其余键；实测直连
// region.getChunkSource().saveLiveChunk + db->flushToPermanentStorage 后立即（0ms）可在 DB 读到 44/43/子区块），
// 再改写 43；若区块未加载或存盘失败 → 跳过写入（绝不手动补 44），避免方块丢失。
bool dbHasChunkKey(int cx, int cz, int dim, int type) {
    auto db = ll::service::getDBStorage();
    if (!db) return false;
    std::string tmp;
    return db->loadData(chunkDbKey(cx, cz, dim, type), tmp, DBHelpers::Category::Chunk) && !tmp.empty();
}

bool dbHasSubChunkKey(int cx, int cz, int dim, int yIndex) {
    auto db = ll::service::getDBStorage();
    if (!db) return false;
    std::string tmp;
    return db->loadData(chunkDbKey(cx, cz, dim, 47, yIndex), tmp, DBHelpers::Category::Chunk) && !tmp.empty();
}

bool ensureChunkFullySaved(int cx, int cz, int dim) {
    if (dbHasChunkKey(cx, cz, dim, 44)) return true;
    BlockSource* region = currentServerRegion();
    LevelChunk*  chunk  = region ? getLoadedChunk(*region, cx, cz) : nullptr;
    if (!chunk) {
        diag::log("Chunk save: chunk (%d,%d) key44 missing & not loaded -> skip (no 44 injection)", cx, cz);
        return false;
    }
    chunk->mSaveNonActorDataIfDirty = true;
    chunk->mSaveIfNeverSaved        = true;
    auto const t0    = Clock::now();
    bool const saved = region->getChunkSource().saveLiveChunk(*chunk);
    if (auto db = ll::service::getDBStorage()) db->flushToPermanentStorage();
    // saveLiveChunk 走 I/O 批处理，落盘是异步的（实测 0~数百 ms）；轮询等 44 + 43 + 子区块键出现，最多约 1.2s。
    // 必须在游戏完整存盘（方块 + 44 + 43）之后才允许写 43/45；否则游戏重进会把区块当成“空区块”→ 方块消失。
    bool has44 = false, has43 = false, hasSub = false;
    for (int i = 0; i < 80; ++i) {
        has44  = dbHasChunkKey(cx, cz, dim, 44);
        has43  = dbHasChunkKey(cx, cz, dim, 43);
        hasSub = dbHasSubChunkKey(cx, cz, dim, 252); // 子区块 y=-4（y=-64..-49），当前世界最小高度 -64
        if (has44 && has43) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    long long const waitedMs = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
    diag::log(
        "Chunk save: chunk (%d,%d) full save before write: saveLive=%d key44=%d key43=%d sub(-4)=%d waited=%lldms",
        cx, cz, saved ? 1 : 0, has44 ? 1 : 0, has43 ? 1 : 0, hasSub ? 1 : 0, waitedMs
    );
    return has44 && has43;
}

// 直接改写 LevelDB 里该区块的群系数据。返回 0=没有群系数据，1=改了 Data3D，2=改了 Data2D，-1=失败
int editRawBiomeDb(int cx, int cz, int dim, uint8_t const* selectedCols, int targetId) {
    auto db = ll::service::getDBStorage();
    if (!db) return -1;
    if (!dbHasChunkKey(cx, cz, dim, 44)) {
        if (!ensureChunkFullySaved(cx, cz, dim)) {
            diag::log("Biome raw edit skipped chunk (%d,%d): key44 missing & full save failed", cx, cz);
            return 0;
        }
    }
    std::string raw3d;
    if (db->loadData(chunkDbKey(cx, cz, dim, 43), raw3d, DBHelpers::Category::Chunk) && raw3d.size() >= 512) {
        std::string out;
        if (!applyTargetToData3d(raw3d, selectedCols, targetId, out)) return -1;
        db->saveData(chunkDbKey(cx, cz, dim, 43), std::move(out), DBHelpers::Category::Chunk);
        return 1;
    }
    std::string raw2d;
    if (db->loadData(chunkDbKey(cx, cz, dim, 45), raw2d, DBHelpers::Category::Chunk) && raw2d.size() == 768) {
        for (int i = 0; i < 256; ++i) {
            if (selectedCols[i]) raw2d[512 + i] = static_cast<char>(targetId);
        }
        db->saveData(chunkDbKey(cx, cz, dim, 45), std::move(raw2d), DBHelpers::Category::Chunk);
        return 2;
    }
    return 0;
}

// 读取 LevelDB 中该区块某列某层的群系（用于校验群系改动是否真正落盘）
int rawDbBiomeAt(int cx, int cz, int dim, int colIdx, int rel) {
    auto db = ll::service::getDBStorage();
    if (!db) return -1;
    std::string raw3d;
    if (db->loadData(chunkDbKey(cx, cz, dim, 43), raw3d, DBHelpers::Category::Chunk) && raw3d.size() >= 512) {
        std::vector<std::vector<int>> layers;
        if (decodeData3dBiomes(raw3d, layers) && !layers.empty()) {
            rel = std::clamp(rel, 0, static_cast<int>(layers.size()) - 1);
            return layers[rel][colIdx];
        }
    }
    std::string raw2d;
    if (db->loadData(chunkDbKey(cx, cz, dim, 45), raw2d, DBHelpers::Category::Chunk) && raw2d.size() == 768) {
        return static_cast<unsigned char>(raw2d[512 + colIdx]);
    }
    return -1;
}

// ---- 群系写后延迟复核（防止游戏并发保存把旧群系覆盖回 DB）----
// 新生成区块在填充时，游戏自身的初始保存可能仍在进行/随后才发生：若它序列化的是填充前的旧状态并在
// 我们写入 DB 之后落盘，DB 会被覆盖回旧群系，而脏标记又不保证再次保存 → 退出重进后部分区块没变。
// 因此填充后登记延迟复核：若 DB 抽样列不是目标群系、区块仍加载且内存仍是目标群系，就用内存重新序列化并重写。
struct BiomeRecheck {
    int                     cx = 0, cz = 0, dim = 0;
    int                     targetId = 0;
    int                     colIdx = 0, sampleRel = 0;
    int                     attempts = 0;
    std::array<uint8_t, 32> selBits{};
    Clock::time_point       due{};
};

constexpr int kBiomeRecheckAttempts = 6;
std::vector<BiomeRecheck> gBiomeRechecks;
std::mutex                gBiomeRecheckMtx;

std::chrono::milliseconds biomeRecheckDelay(int remaining) {
    static int const delaysMs[] = {700, 1200, 2000, 3500, 6000, 10000};
    int const         idx        = std::clamp(kBiomeRecheckAttempts - remaining, 0, 5);
    return std::chrono::milliseconds(delaysMs[idx]);
}

void addBiomeRecheck(int cx, int cz, int dim, int targetId, int colIdx, int sampleRel, uint8_t const* sel) {
    BiomeRecheck rc;
    rc.cx        = cx;
    rc.cz        = cz;
    rc.dim       = dim;
    rc.targetId  = targetId;
    rc.colIdx    = colIdx;
    rc.sampleRel = sampleRel;
    rc.attempts  = kBiomeRecheckAttempts;
    for (int i = 0; i < 256; ++i) {
        if (sel[i]) rc.selBits[i >> 3] = static_cast<uint8_t>(rc.selBits[i >> 3] | (1u << (i & 7)));
    }
    rc.due = Clock::now() + biomeRecheckDelay(rc.attempts);
    std::lock_guard<std::mutex> lock(gBiomeRecheckMtx);
    for (auto& it : gBiomeRechecks) {
        if (it.cx == cx && it.cz == cz && it.dim == dim) {
            it = rc;
            return;
        }
    }
    if (gBiomeRechecks.size() >= 64) gBiomeRechecks.erase(gBiomeRechecks.begin());
    gBiomeRechecks.push_back(rc);
}

// ---- 可加载/可编辑范围扫描（只读；服务端已加载区块）----
// 从玩家所在区块向外逐环扫描，直到出现整环都没有已加载区块为止（或达到上限 ±kLoadRangeMaxRadius）；
// 实测已加载范围大致为「渲染距离 + 2」的圆角方形（模拟距离只影响 tick，不影响加载/可编辑范围），
// 所以按实际扫描结果标出，不依赖设置读取；只读 getLoadedChunk，不做任何内存强制加载/覆写。
constexpr int kLoadRangeMaxRadius  = 100; // 覆盖到渲染距离 96+ 的世界
constexpr int kLoadRangeBitsSide   = kLoadRangeMaxRadius * 2 + 1;
constexpr int kLoadRangeChecksTick = 1200; // 每 tick 最多检查的区块数（典型 24~32 渲染距离 3~7 tick 扫完）

struct LoadScanState {
    bool                 active = false;
    int                  cx = 0, cz = 0, dim = 0;
    int                  ring       = 0; // 当前扫描环（0 = 仅玩家所在区块）
    int                  k          = 0; // 当前环内位置 0..8*ring-1
    int                  ringLoaded = 0;
    int                  total      = 0;
    int                  minDx = 0, maxDx = 0, minDz = 0, maxDz = 0;
    int                  resultRadius = 0;
    std::vector<uint8_t> bits;
    Clock::time_point    nextAt{};
};
LoadScanState gLoadScan;

// 第 r 环的第 k 个偏移（k = 0..8r-1）：上边(2r+1) → 右边(2r) → 下边(2r) → 左边(2r-1)
void loadRingCoord(int r, int k, int& dx, int& dz) {
    if (k <= 2 * r) {
        dx = -r + k;
        dz = -r;
        return;
    }
    k -= 2 * r + 1;
    if (k < 2 * r) {
        dx = r;
        dz = -r + 1 + k;
        return;
    }
    k -= 2 * r;
    if (k < 2 * r) {
        dx = r - 1 - k;
        dz = r;
        return;
    }
    k -= 2 * r;
    dx = -r;
    dz = r - 1 - k;
}

void updateLoadRange() {
    auto& w = world();
    if (!w.inWorld) {
        bool clear = gLoadScan.active;
        gLoadScan  = LoadScanState{};
        {
            std::lock_guard<std::mutex> lock(g.mtx);
            clear = clear || g.loadRange.valid;
            if (clear) g.loadRange = LoadRange{};
        }
        return;
    }
    auto const now = Clock::now();
    int const  pcx = static_cast<int>(std::floor(w.playerX / 16.0f));
    int const  pcz = static_cast<int>(std::floor(w.playerZ / 16.0f));
    if (gLoadScan.active && (gLoadScan.cx != pcx || gLoadScan.cz != pcz || gLoadScan.dim != w.dimId)) {
        gLoadScan = LoadScanState{}; // 玩家换区块：重新开始扫描
    }
    if (!gLoadScan.active) {
        if (now < gLoadScan.nextAt) return;
        auto* region = currentServerRegion();
        if (!region) return;
        gLoadScan            = LoadScanState{};
        gLoadScan.active     = true;
        gLoadScan.cx         = pcx;
        gLoadScan.cz         = pcz;
        gLoadScan.dim        = w.dimId;
        gLoadScan.bits.assign(static_cast<size_t>(kLoadRangeBitsSide) * kLoadRangeBitsSide, 0);
    }
    auto* region = currentServerRegion();
    if (!region) {
        gLoadScan = LoadScanState{};
        return;
    }
    int  budget   = kLoadRangeChecksTick;
    bool finished = false;
    while (budget > 0 && !finished) {
        if (gLoadScan.ring == 0) {
            --budget;
            if (getLoadedChunk(*region, gLoadScan.cx, gLoadScan.cz)) {
                size_t const idx = static_cast<size_t>(kLoadRangeMaxRadius) * kLoadRangeBitsSide + kLoadRangeMaxRadius;
                gLoadScan.bits[idx] = 1;
                gLoadScan.total     = 1;
                gLoadScan.minDx = gLoadScan.maxDx = 0;
                gLoadScan.minDz = gLoadScan.maxDz = 0;
            }
            gLoadScan.ring       = 1;
            gLoadScan.k          = 0;
            gLoadScan.ringLoaded = 0;
            continue;
        }
        int const r = gLoadScan.ring;
        int const n = 8 * r;
        int const step = std::min(n - gLoadScan.k, budget);
        for (int s = 0; s < step; ++s, ++gLoadScan.k, --budget) {
            int dx = 0, dz = 0;
            loadRingCoord(r, gLoadScan.k, dx, dz);
            if (!getLoadedChunk(*region, gLoadScan.cx + dx, gLoadScan.cz + dz)) continue;
            size_t const idx = static_cast<size_t>(dz + kLoadRangeMaxRadius) * kLoadRangeBitsSide + (dx + kLoadRangeMaxRadius);
            gLoadScan.bits[idx] = 1;
            ++gLoadScan.ringLoaded;
            ++gLoadScan.total;
            gLoadScan.minDx = std::min(gLoadScan.minDx, dx);
            gLoadScan.maxDx = std::max(gLoadScan.maxDx, dx);
            gLoadScan.minDz = std::min(gLoadScan.minDz, dz);
            gLoadScan.maxDz = std::max(gLoadScan.maxDz, dz);
        }
        if (gLoadScan.k < n) continue;
        if (gLoadScan.ringLoaded == 0) {
            finished             = true;
            gLoadScan.resultRadius = r - 1;
        } else if (r >= kLoadRangeMaxRadius) {
            finished             = true;
            gLoadScan.resultRadius = r;
        } else {
            gLoadScan.ring++;
            gLoadScan.k          = 0;
            gLoadScan.ringLoaded = 0;
        }
    }
    if (!finished) return;

    int const R = std::clamp(gLoadScan.resultRadius, 0, kLoadRangeMaxRadius);
    int const side2 = R * 2 + 1;
    LoadRange lr;
    lr.valid  = true;
    lr.cx     = gLoadScan.cx;
    lr.cz     = gLoadScan.cz;
    lr.dim    = gLoadScan.dim;
    lr.radius = R;
    lr.count  = gLoadScan.total;
    lr.bits.assign(static_cast<size_t>(side2) * side2, 0);
    for (int dz = -R; dz <= R; ++dz) {
        for (int dx = -R; dx <= R; ++dx) {
            if (gLoadScan.bits[static_cast<size_t>(dz + kLoadRangeMaxRadius) * kLoadRangeBitsSide + (dx + kLoadRangeMaxRadius)]) {
                lr.bits[static_cast<size_t>(dz + R) * side2 + (dx + R)] = 1;
            }
        }
    }
    if (lr.count > 0) {
        lr.minDx = std::clamp(gLoadScan.minDx, -R, R);
        lr.maxDx = std::clamp(gLoadScan.maxDx, -R, R);
        lr.minDz = std::clamp(gLoadScan.minDz, -R, R);
        lr.maxDz = std::clamp(gLoadScan.maxDz, -R, R);
    }
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        lr.generation = ++g.loadRangeGen;
        g.loadRange   = std::move(lr);
    }
    gLoadScan        = LoadScanState{};
    gLoadScan.nextAt = Clock::now() + std::chrono::milliseconds(1500);
}

void processBiomeRechecks() {
    if (!world().inWorld) {
        bool had = false;
        {
            std::lock_guard<std::mutex> lock(gBiomeRecheckMtx);
            had = !gBiomeRechecks.empty();
            gBiomeRechecks.clear();
        }
        if (had) diag::log("Biome recheck: cleared (left world)");
        return;
    }
    if (gJob.kind != JobKind::None) return;
    std::vector<BiomeRecheck> due;
    {
        std::lock_guard<std::mutex> lock(gBiomeRecheckMtx);
        auto const                  now = Clock::now();
        for (auto it = gBiomeRechecks.begin(); it != gBiomeRechecks.end();) {
            if (now >= it->due) {
                due.push_back(*it);
                it = gBiomeRechecks.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (due.empty()) return;

    constexpr int kTopRel = 383; // 最高一层（Y=319）：用于确认“整列”都在 DB 里（空层/旧数据能被发现）
    BlockSource*  region  = currentServerRegion();
    auto const    db      = ll::service::getDBStorage();
    for (auto& r : due) {
        int  dbv   = rawDbBiomeAt(r.cx, r.cz, r.dim, r.colIdx, r.sampleRel);
        int  dbTop = rawDbBiomeAt(r.cx, r.cz, r.dim, r.colIdx, kTopRel);
        bool ok    = dbv == r.targetId && dbTop == r.targetId;
        bool rewrote = false;
        int  memv    = -1;
        if (!ok) {
            LevelChunk* chunk = region ? getLoadedChunk(*region, r.cx, r.cz) : nullptr;
            if (chunk) {
                ChunkBlockPos const p{
                    static_cast<uchar>(r.colIdx % 16),
                    ChunkLocalHeight{static_cast<short>(r.sampleRel)},
                    static_cast<uchar>(r.colIdx / 16)
                };
                memv = static_cast<int>(chunk->getBiome(p).mId.get().mValue);
            }
            if (chunk && memv == r.targetId && db) {
                std::array<uint8_t, 256> sel{};
                for (int i = 0; i < 256; ++i) sel[i] = (r.selBits[i >> 3] >> (i & 7)) & 1;
                std::string payload, out;
                if (buildLiveData3d(*chunk, r.cx, r.cz, r.dim, payload)
                    && applyTargetToData3d(payload, sel.data(), r.targetId, out)) {
                    std::vector<std::vector<int>> chk;
                    bool                          good = decodeData3dBiomes(out, chk) && !chk.empty();
                    if (good) {
                        int const top = static_cast<int>(chk.size()) - 1;
                        for (auto& layer : chk) {
                            if (layer[r.colIdx] != r.targetId) {
                                good = false;
                                break;
                            }
                        }
                        (void)top;
                    }
                    if (good && (dbHasChunkKey(r.cx, r.cz, r.dim, 44) || ensureChunkFullySaved(r.cx, r.cz, r.dim))) {
                        db->saveData(chunkDbKey(r.cx, r.cz, r.dim, 43), std::move(out), DBHelpers::Category::Chunk);
                        rewrote = true;
                        dbv     = rawDbBiomeAt(r.cx, r.cz, r.dim, r.colIdx, r.sampleRel);
                        dbTop   = rawDbBiomeAt(r.cx, r.cz, r.dim, r.colIdx, kTopRel);
                        ok      = dbv == r.targetId && dbTop == r.targetId;
                    }
                }
            }
        }
        if (ok) {
            if (rewrote) {
                diag::log(
                    "Biome recheck: chunk (%d,%d) rewrote Data3D -> db=%d/%d (target=%d)",
                    r.cx, r.cz, dbv, dbTop, r.targetId
                );
            }
            // 稳定也继续保留后续复核（游戏可能在之后自动保存时把旧数据/空层写回来）
            if (r.attempts > 1) {
                r.attempts -= 1;
                r.due = Clock::now() + biomeRecheckDelay(r.attempts);
                std::lock_guard<std::mutex> lock(gBiomeRecheckMtx);
                gBiomeRechecks.push_back(r);
            }
            continue;
        }
        // 仍未修正：区块未加载 / 内存已变 / 写回失败 → 递减重试
        if (r.attempts > 1) {
            r.attempts -= 1;
            r.due = Clock::now() + biomeRecheckDelay(r.attempts);
            std::lock_guard<std::mutex> lock(gBiomeRecheckMtx);
            gBiomeRechecks.push_back(r);
            diag::log(
                "Biome recheck: chunk (%d,%d) db=%d/%d mem=%d loaded=%d (retry, left=%d)",
                r.cx, r.cz, dbv, dbTop, memv, (region && getLoadedChunk(*region, r.cx, r.cz)) ? 1 : 0, r.attempts
            );
        } else {
            diag::log(
                "Biome recheck: chunk (%d,%d) db=%d/%d mem=%d (gave up)",
                r.cx, r.cz, dbv, dbTop, memv
            );
        }
    }
}

// 已加载区块：把改过的群系真正写进 LevelDB，并用 DB 回读校验。
// 根因 1（2026-12-25 实测）：region.getChunkSource().saveLiveChunk() 返回 true 但 LevelDB 完全没变
// （区块源外层是包装层，真正的 DBChunkStorage 不在其 mParent 链上/不落盘群系）。
// 根因 2（2026-12-26 实测，新生成区块）：DB 里还没有该区块的 Data3D 时 raw 改写拿不到数据；
// 只置脏标记等游戏退出保存并不可靠（新世界 16 区块实测：退出后 11 个仍无 Data3D；另有区块的
// 游戏初始保存与填充并发，把旧群系写进 DB）→ 退出重进后部分区块群系没变。
// 根因 3（2026-12-26 实测，空子区块）：把 0xFF 空层（解码 255）与目标群系混进同一调色板后，
// 游戏加载器不接受该 Data3D，重进后整块群系回退成默认沙漠（表面/深层都不变）→ 必须把空层里的
// 非选中列填成该列原群系（见 applyTargetToData3d），输出调色板里不出现 255。
// 修复：
//   1) 内存 _setBiome + 回写 2D 后，若 DB 已有 Data3D → 按选区列直接改写（归一化空层）并回读校验；
//   2) 若 DB 还没有（新生成/未存盘）→ 用内存 serializeBiomes() 现场生成 Data3D
//      （512 高度图 + 群系，格式与游戏自身保存一致），归一化后整列改为目标群系写入并回读校验；
//   3) 置脏标记，并登记延迟复核（0.7s/1.2s/2s/3.5s/6s/10s，含顶层抽样）：若期间游戏保存把旧群系
//      或空层写回 DB，且区块仍加载、内存仍是目标群系，则用内存重新序列化并重写 DB。
// 返回：1 = 已有 DB 数据直接改写成功；2 = 改了 Data2D；3 = 现场序列化写入 Data3D 成功；0 = 失败
int persistLoadedBiome(
    BlockSource&    region,
    LevelChunk&     chunk,
    int             cx,
    int             cz,
    int             dim,
    uint8_t const*  sel,
    int             targetId,
    int             colIdx,
    int             sampleRel
) {
    (void)region;
    constexpr int kTopRel = 383;
    chunk.mSaveNonActorDataIfDirty = true;
    chunk.mSaveIfNeverSaved        = true;
    int const before    = rawDbBiomeAt(cx, cz, dim, colIdx, sampleRel);
    int const kind      = editRawBiomeDb(cx, cz, dim, sel, targetId);
    int       after     = rawDbBiomeAt(cx, cz, dim, colIdx, sampleRel);
    int       afterTop  = rawDbBiomeAt(cx, cz, dim, colIdx, kTopRel);
    int       live      = 0;
    int       serSz     = 0;
    if (after != targetId || afterTop != targetId) {
        std::string payload;
        if (buildLiveData3d(chunk, cx, cz, dim, payload)) {
            serSz = static_cast<int>(payload.size()) - 512;
            std::string out;
            if (applyTargetToData3d(payload, sel, targetId, out)) {
                std::vector<std::vector<int>> chk;
                bool                          ok = decodeData3dBiomes(out, chk) && !chk.empty();
                if (ok) {
                    for (auto& layer : chk) {
                        if (layer[colIdx] != targetId) {
                            ok = false;
                            break;
                        }
                    }
                }
                if (ok) {
                    if (auto db = ll::service::getDBStorage()) {
                        if (dbHasChunkKey(cx, cz, dim, 44) || ensureChunkFullySaved(cx, cz, dim)) {
                            db->saveData(chunkDbKey(cx, cz, dim, 43), std::move(out), DBHelpers::Category::Chunk);
                            live     = 1;
                            after    = rawDbBiomeAt(cx, cz, dim, colIdx, sampleRel);
                            afterTop = rawDbBiomeAt(cx, cz, dim, colIdx, kTopRel);
                        }
                    }
                }
            }
        }
    }
    addBiomeRecheck(cx, cz, dim, targetId, colIdx, sampleRel, sel);
    if (after != targetId || afterTop != targetId) {
        diag::log(
            "Biome save skipped chunk (%d,%d): not persisted (key44=%d; 未保存的新区块已安全跳过，不补写 44)",
            cx, cz, dbHasChunkKey(cx, cz, dim, 44) ? 1 : 0
        );
    }
    diag::log(
        "Biome save: chunk (%d,%d) raw kind=%d live=%d ser=%d db=%d/%d (before=%d target=%d)",
        cx, cz, kind, live, serSz, after, afterTop, before, targetId
    );
    if (after == targetId && afterTop == targetId) {
        if (live) return 3;
        return kind == 2 ? 2 : 1;
    }
    return 0;
}

} // namespace

bool stepBiomeProbe(Job& job) {
    BlockSource* region = currentServerRegion();
    if (!region) return failJob(job, "单人服务端不可用");
    if (!getLoadedChunk(*region, job.x1 >> 4, job.z1 >> 4)) {
        return failJob(job, "方块所在区块未加载，无法读取群系");
    }
    Biome const& b = region->getBiome(BlockPos(job.x1, job.y1, job.z1));
    BiomeProbe   pr;
    pr.valid   = true;
    pr.x       = job.x1;
    pr.y       = job.y1;
    pr.z       = job.z1;
    pr.biomeId = static_cast<int>(b.mId.get().mValue);
    pr.name    = stripBiomePrefix(b.mHash.get().mStr);
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        pr.generation = ++g.biomeProbeGen;
        g.biomeProbe  = pr;
    }
    diag::log("Biome probe (%d,%d,%d): id=%d name=%s", pr.x, pr.y, pr.z, pr.biomeId, pr.name.c_str());
    job.result = "方块 (" + std::to_string(pr.x) + ", " + std::to_string(pr.y) + ", " + std::to_string(pr.z) + ") 的群系："
               + biomeDisplayName(pr.name) + "（id " + std::to_string(pr.biomeId) + "）";
    return true;
}

bool stepBiomeFill(Job& job, Clock::time_point deadline) {
    BlockSource* region = currentServerRegion();
    auto         level  = ll::service::getLevel();
    if (!region || !level) return failJob(job, "单人服务端不可用");
    BiomeRegistry& reg = level->getBiomeRegistry();
    ensureBiomeList(reg);
    Biome const* target = findBiomeById(reg, job.biomeId);
    if (!target) {
        return failJob(job, "未找到群系 id=" + std::to_string(job.biomeId) + "（请先在「群系」页等群系列表加载完成）");
    }
    int const targetId = job.biomeId;

    if (job.phase == 0) {
        bool any = false;
        int  x1 = 0, z1 = 0, x2 = 0, z2 = 0;
        for (auto const& op : job.selOps) {
            if (!op.add) continue;
            if (!any) {
                x1  = op.r.x1;
                z1  = op.r.z1;
                x2  = op.r.x2;
                z2  = op.r.z2;
                any = true;
            } else {
                x1 = std::min(x1, op.r.x1);
                z1 = std::min(z1, op.r.z1);
                x2 = std::max(x2, op.r.x2);
                z2 = std::max(z2, op.r.z2);
            }
        }
        if (!any) return failJob(job, "选区为空");
        int const cx1 = x1 >> 4, cx2 = x2 >> 4;
        int const cz1 = z1 >> 4, cz2 = z2 >> 4;
        job.originX = cx1;
        job.originZ = cz1;
        job.sx      = cx2 - cx1 + 1;
        job.sz      = cz2 - cz1 + 1;
        job.total   = static_cast<size_t>(job.sx) * job.sz;
        job.cursor  = 0;
        job.phase   = 1;
        job.placed  = 0;
        job.cleared = 0;
        job.skipped = 0;
        job.beSet   = 0;
        job.failCount = 0;
    }

    int const yMin   = std::max<int>(region->mMinHeight, -64);
    int const yMax   = std::min<int>(region->mMaxHeight, 319);
    int const height = yMax - yMin + 1;

    while (job.cursor < job.total) {
        size_t const idx = job.cursor++;
        int const    cx  = job.originX + static_cast<int>(idx / job.sz);
        int const    cz  = job.originZ + static_cast<int>(idx % job.sz);

        uint8_t sel[256] = {0};
        int     cols     = 0;
        for (int z = 0; z < 16; ++z) {
            for (int x = 0; x < 16; ++x) {
                if (pointInSelOps(job.selOps, cx * 16 + x, cz * 16 + z)) {
                    sel[z * 16 + x] = 1;
                    ++cols;
                }
            }
        }
        if (cols == 0) continue;

        LevelChunk* chunk = getLoadedChunk(*region, cx, cz);
        if (chunk) {
            int sampleX = 0, sampleZ = 0;
            for (int z = 0; z < 16 && sampleX == 0 && sampleZ == 0; ++z) {
                for (int x = 0; x < 16; ++x) {
                    if (sel[z * 16 + x]) {
                        sampleX = x;
                        sampleZ = z;
                        break;
                    }
                }
            }
            int const surf      = chunk->mHeightmap.get()[sampleZ * 16 + sampleX].mVal + yMin;
            int const sampleRel = std::clamp(surf - yMin, 0, height - 1);

            auto relId = [&](int rx, int rz, int rel) -> int {
                ChunkBlockPos const p{
                    static_cast<uchar>(rx),
                    ChunkLocalHeight{static_cast<short>(rel)},
                    static_cast<uchar>(rz)
                };
                return static_cast<int>(chunk->getBiome(p).mId.get().mValue);
            };

            // 1) 整列设置（用游戏的 _setBiome；fillYDimension=true 期望填满整列）
            for (int z = 0; z < 16; ++z) {
                for (int x = 0; x < 16; ++x) {
                    if (!sel[z * 16 + x]) continue;
                    chunk->_setBiome(
                        *target,
                        ChunkBlockPos{static_cast<uchar>(x), ChunkLocalHeight{0}, static_cast<uchar>(z)},
                        true
                    );
                }
            }
            auto checkVerify = [&]() {
                return relId(sampleX, sampleZ, sampleRel) == targetId
                    && relId(sampleX, sampleZ, sampleRel / 2) == targetId
                    && relId(sampleX, sampleZ, sampleRel * 3 / 4) == targetId;
            };
            bool okAll = checkVerify();
            char const* mode = "fillY";
            if (!okAll) {
                // 回退：逐 Y 写入（fillYDimension=false）
                mode = "perY";
                for (int z = 0; z < 16; ++z) {
                    for (int x = 0; x < 16; ++x) {
                        if (!sel[z * 16 + x]) continue;
                        for (int rel = 0; rel < height; ++rel) {
                            chunk->_setBiome(
                                *target,
                                ChunkBlockPos{
                                    static_cast<uchar>(x),
                                    ChunkLocalHeight{static_cast<short>(rel)},
                                    static_cast<uchar>(z)
                                },
                                false
                            );
                        }
                    }
                }
                okAll = checkVerify();
            }

            // 2) 2D 群系数组（旧版/回退用；索引 = z*16+x）
            {
                auto& arr = chunk->mBiomes.get().m2DBiomes.get();
                for (int i = 0; i < 256; ++i) {
                    if (sel[i]) arr[i] = BiomeIdType{static_cast<ushort>(targetId)};
                }
            }
            // 3) 存盘：直接改写 LevelDB 的 Data3D / Data2D 并回读校验（saveLiveChunk 实测不落盘群系）；
            //    同时置脏标记，退出/保存时游戏会用内存里的新群系整块重存。
            int const sampleIdx = sampleZ * 16 + sampleX;
            int const savePath  = persistLoadedBiome(*region, *chunk, cx, cz, job.dim, sel, targetId, sampleIdx, sampleRel);
            bool const dbOk     = savePath != 0;

            diag::log(
                "Biome fill chunk (%d,%d) dim=%d: cols=%d mode=%s verify=%d dbSaved=%d(path=%d) sample=(%d,%d) surfRel=%d read@rel0/mid/surf=%d/%d/%d target=%d",
                cx,
                cz,
                job.dim,
                cols,
                mode,
                okAll ? 1 : 0,
                dbOk ? 1 : 0,
                savePath,
                sampleX,
                sampleZ,
                sampleRel,
                relId(sampleX, sampleZ, 0),
                relId(sampleX, sampleZ, sampleRel / 2),
                relId(sampleX, sampleZ, sampleRel),
                targetId
            );
            if (okAll && dbOk) {
                ++job.placed;
                job.beSet += cols;
            } else {
                if (okAll && !dbOk) {
                    diag::log(
                        "Biome fill: chunk (%d,%d) skipped: chunk not fully saved by game (key44 missing) — 不写 44，避免方块丢失",
                        cx, cz
                    );
                }
                ++job.failCount;
            }
        } else {
            if (!job.includeUnloaded) {
                ++job.skipped;
                continue;
            }
            int const kind = editRawBiomeDb(cx, cz, job.dim, sel, targetId);
            if (kind > 0) {
                ++job.cleared;
                job.beSet += cols;
            } else if (kind == 0) {
                ++job.skipped;
            } else {
                ++job.failCount;
            }
            diag::log(
                "Biome raw edit chunk (%d,%d) dim=%d: kind=%d cols=%d target=%d",
                cx,
                cz,
                job.dim,
                kind,
                cols,
                targetId
            );
        }
        if ((job.cursor & 3) == 0 && Clock::now() >= deadline) return false;
    }

    std::string const name = stripBiomePrefix(target->mHash.get().mStr);
    std::string const disp = biomeDisplayName(name);
    diag::log(
        "Biome fill done: target=%d(%s) loaded=%d unloaded=%d skipped=%d fail=%d cols=%d",
        targetId,
        name.c_str(),
        job.placed,
        job.cleared,
        job.skipped,
        job.failCount,
        job.beSet
    );
    std::string skipNote;
    if (job.skipped > 0) {
        skipNote = "（未加载或未保存过群系数据，不会生效——请在地图「加载范围」内选择可加载区块）";
    }
    job.result = "已将选区群系改为 " + disp + "（id " + std::to_string(targetId) + "）：已加载区块 " + std::to_string(job.placed)
               + " 个（内存修改 + 直接写回 LevelDB 并回读校验，新生成区块现场生成 Data3D 写入并延迟复核）、未加载区块 " + std::to_string(job.cleared)
               + " 个（直接改写 LevelDB 的 Data3D/Data2D；仅已保存过数据的区块可生效）、跳过 " + std::to_string(job.skipped) + " 个"
               + skipNote + "、失败 " + std::to_string(job.failCount) + " 个；共 " + std::to_string(job.beSet)
               + " 列；退出重进后生效（或重新加载区块）；地形颜色、刷怪等随后更新"
               + (job.failCount > 0
                      ? "；失败 " + std::to_string(job.failCount)
                            + " 个（若为尚未被游戏保存的新区块：已安全跳过、未写 44、方块保持完整，请退出重进后再试）"
                      : "");
    if (job.placed + job.cleared > 0) {
        setReloadHint("群系已修改（" + disp + "）：退出重进后生效（或重新加载区块）");
    }
    return true;
}

bool stepJob(Job& job, Clock::time_point deadline) {
    switch (job.kind) {
    case JobKind::StructExport:
    case JobKind::ChunkCopy:
        return stepReadVolume(job, deadline);
    case JobKind::StructImport:
    case JobKind::ChunkPaste:
        return stepApplyVolume(job, deadline);
    case JobKind::ClipSave:
    case JobKind::ClipLoad:
        return stepClipboardFile(job);
    case JobKind::HsaRead:
    case JobKind::HsaSave:
        return stepHsa(job);
    case JobKind::HsaScan:
        return stepHsaScan(job, deadline);
    case JobKind::HsaBatchAdd:
        return stepHsaBatchAdd(job, deadline);
    case JobKind::HsaAddAt:
        return stepHsaAddAt(job);
    case JobKind::HsaAddAtMany:
        return stepHsaAddAtMany(job, deadline);
    case JobKind::HsaBlockAdd:
        return stepHsaBlockAdd(job, deadline);
    case JobKind::BiomeProbe:
        return stepBiomeProbe(job);
    case JobKind::BiomeFill:
        return stepBiomeFill(job, deadline);
    default:
        return true;
    }
}

void enqueue(Job&& job) {
    std::lock_guard<std::mutex> lock(g.mtx);
    g.pending.push_back(std::move(job));
}

} // namespace

// ---------------------------------------------------------------------------
// 公共接口
// ---------------------------------------------------------------------------

void requestStructureExport(int x1, int y1, int z1, int x2, int y2, int z2, std::string name) {
    Job j;
    j.kind  = JobKind::StructExport;
    j.label = "导出结构";
    j.x1    = x1;
    j.y1    = y1;
    j.z1    = z1;
    j.x2    = x2;
    j.y2    = y2;
    j.z2    = z2;
    j.dim   = world().dimId;
    j.name  = std::move(name);
    j.withEntities = true;
    enqueue(std::move(j));
}

void requestStructureImport(std::string file, int ox, int oy, int oz, bool withEntities) {
    Job j;
    j.kind  = JobKind::StructImport;
    j.label = "导入结构";
    j.name  = std::move(file);
    j.ox    = ox;
    j.oy    = oy;
    j.oz    = oz;
    j.dim   = world().dimId;
    j.withEntities = withEntities;
    enqueue(std::move(j));
}

void requestChunkCopy(int cx, int cz, int dim) {
    Job j;
    j.kind  = JobKind::ChunkCopy;
    j.label = "复制区块";
    j.cx    = cx;
    j.cz    = cz;
    j.dim   = dim;
    enqueue(std::move(j));
}

void requestChunkPaste(int tx, int tz, int dim, bool withEntities, bool withHsa) {
    Job j;
    j.kind  = JobKind::ChunkPaste;
    j.label = "粘贴区块";
    j.tx    = tx;
    j.tz    = tz;
    j.dim   = dim;
    j.withEntities = withEntities;
    j.withHsa      = withHsa;
    enqueue(std::move(j));
}

void requestClipboardSave(std::string name) {
    Job j;
    j.kind  = JobKind::ClipSave;
    j.label = "保存区块剪贴板";
    j.name  = std::move(name);
    enqueue(std::move(j));
}

void requestClipboardLoad(std::string name) {
    Job j;
    j.kind  = JobKind::ClipLoad;
    j.label = "读取区块文件";
    j.name  = std::move(name);
    enqueue(std::move(j));
}

void requestHsaRead(int cx, int cz, int dim) {
    Job j;
    j.kind  = JobKind::HsaRead;
    j.label = "读取 HSA";
    j.cx    = cx;
    j.cz    = cz;
    j.dim   = dim;
    enqueue(std::move(j));
}

void requestHsaSave(int cx, int cz, int dim, std::vector<HsaBox> boxes) {
    Job j;
    j.kind     = JobKind::HsaSave;
    j.label    = "保存 HSA";
    j.cx       = cx;
    j.cz       = cz;
    j.dim      = dim;
    j.hsaBoxes = std::move(boxes);
    enqueue(std::move(j));
}

void requestHsaScan(int cx, int cz, int dim, int radius) {
    Job j;
    j.kind       = JobKind::HsaScan;
    j.label      = "扫描附近 HSA";
    j.cx         = cx;
    j.cz         = cz;
    j.dim        = dim;
    j.scanRadius = std::clamp(radius, 1, 16);
    enqueue(std::move(j));
}

void requestHsaBatchAdd(int x1, int z1, int x2, int z2, int dim, int type, bool duplicate) {
    Job j;
    j.kind         = JobKind::HsaBatchAdd;
    j.label        = "批量添加整区块 HSA";
    j.x1           = x1;
    j.z1           = z1;
    j.x2           = x2;
    j.z2           = z2;
    j.dim          = dim;
    j.hsaType      = type;
    j.hsaDuplicate = duplicate;
    enqueue(std::move(j));
}

void requestHsaAddAt(int x, int y, int z, int halfSize, int yOff, int dim, int type, bool duplicate) {
    Job j;
    j.kind         = JobKind::HsaAddAt;
    j.label        = "在选中方块位置新增 HSA";
    j.x1           = x;
    j.y1           = y;
    j.z1           = z;
    j.dim          = dim;
    j.hsaType      = type;
    j.hsaHalf      = halfSize;
    j.hsaYOff      = yOff;
    j.hsaDuplicate = duplicate;
    enqueue(std::move(j));
}

void requestHsaAddAtMany(std::vector<HsaPoint> const& points, int halfSize, int yOff, int dim, int type, bool duplicate) {
    Job j;
    j.kind         = JobKind::HsaAddAtMany;
    j.label        = "批量添加 HSA 点位";
    j.points       = points;
    j.dim          = dim;
    j.hsaType      = type;
    j.hsaHalf      = halfSize;
    j.hsaYOff      = yOff;
    j.hsaDuplicate = duplicate;
    enqueue(std::move(j));
}

void requestHsaBlockAdd(int x1, int z1, int x2, int z2, int dim, int type, int halfSize, int yOff, std::string const& blockName, bool duplicate) {
    Job j;
    j.kind         = JobKind::HsaBlockAdd;
    j.label        = "快捷添加 HSA（指定方块上方）";
    j.x1           = x1;
    j.z1           = z1;
    j.x2           = x2;
    j.z2           = z2;
    j.dim          = dim;
    j.hsaType      = type;
    j.hsaHalf      = halfSize;
    j.hsaYOff      = yOff;
    j.hsaDuplicate = duplicate;
    j.name         = blockName;
    enqueue(std::move(j));
}

void requestBiomeProbe(int x, int y, int z, int dim) {
    Job j;
    j.kind  = JobKind::BiomeProbe;
    j.label = "读取群系";
    j.x1    = x;
    j.y1    = y;
    j.z1    = z;
    j.dim   = dim;
    enqueue(std::move(j));
}

void requestBiomeFill(std::vector<SelOp> const& ops, int biomeId, int dim, bool includeUnloaded) {
    Job j;
    j.kind            = JobKind::BiomeFill;
    j.label           = "修改群系";
    j.selOps          = ops;
    j.biomeId         = biomeId;
    j.dim             = dim;
    j.includeUnloaded = includeUnloaded;
    enqueue(std::move(j));
}

std::vector<HsaChunkHit> hsaScan() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.hsaScan;
}

uint64_t hsaScanGeneration() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.hsaScanGen;
}

Status status() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.status;
}

std::string biomeZhName(std::string const& englishName) {
    auto const& t  = biomeZhTable();
    auto        it = t.find(englishName);
    return it == t.end() ? std::string{} : std::string(it->second);
}

std::string biomeDisplayName(std::string const& englishName) {
    std::string const zh = biomeZhName(englishName);
    if (zh.empty()) return englishName;
    return zh + " (" + englishName + ")";
}

std::vector<BiomeInfo> biomeList() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.biomes;
}

std::string biomeName(int id) {
    std::lock_guard<std::mutex> lock(g.mtx);
    for (auto const& b : g.biomes) {
        if (b.id == id) return b.name;
    }
    return "?";
}

LoadRange loadRange() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.loadRange;
}

BiomeProbe biomeProbe() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.biomeProbe;
}

HsaState hsa() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.hsa;
}

bool clipboardValid() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.hasClip;
}

std::string clipboardInfo() {
    std::lock_guard<std::mutex> lock(g.mtx);
    if (!g.hasClip) return "剪贴板为空";
    int hsaN = 0;
    {
        auto& hv = g.clip["hsa"];
        if (hv.getId() == Tag::List) hsaN = static_cast<int>(hv.get<ListTag>().size());
    }
    return "剪贴板：区块 (" + std::to_string(g.clipCx) + ", " + std::to_string(g.clipCz) + ") 维度 "
         + std::to_string(g.clipDim) + "，HSA " + std::to_string(hsaN) + " 个";
}

std::vector<std::string> listStructures() {
    return listFilesIn(structuresDir(), ".mcstructure");
}

std::vector<std::string> listChunkFiles() {
    return listFilesIn(chunksDir(), ".bedichunk");
}

std::string reloadHint() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.reloadHint;
}

void clearReloadHint() {
    std::lock_guard<std::mutex> lock(g.mtx);
    g.reloadHint.clear();
}

bool busy() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.status.running || !g.pending.empty();
}

void requestProbe(int cx, int cz, int dim) {
    std::lock_guard<std::mutex> lock(g.mtx);
    g.pendingProbe = true;
    g.probeCx      = cx;
    g.probeCz      = cz;
    g.probeDim     = dim;
}

ProbeInfo probe() {
    std::lock_guard<std::mutex> lock(g.mtx);
    return g.probeInfo;
}

void process() {
    // 群系列表：进世界后首次调用时从 BiomeRegistry 读取（供地图悬停提示与「群系」页使用）
    {
        bool need = false;
        {
            std::lock_guard<std::mutex> lock(g.mtx);
            need = !g.biomesLoaded;
        }
        if (need && world().inWorld) {
            if (auto level = ll::service::getLevel()) ensureBiomeList(level->getBiomeRegistry());
        }
    }




    // 可加载/可编辑范围（服务端已加载区块）扫描：只读，分 tick 完成
    updateLoadRange();

    // 区块加载状态探测（UI 提示）
    bool doProbe = false;
    int  pcx = 0, pcz = 0;
    {
        std::lock_guard<std::mutex> lock(g.mtx);
        if (g.pendingProbe) {
            g.pendingProbe = false;
            doProbe        = true;
            pcx            = g.probeCx;
            pcz            = g.probeCz;
        }
    }
    if (doProbe) {
        bool        loaded = false;
        BlockSource* region = currentServerRegion();
        if (region) loaded = getLoadedChunk(*region, pcx, pcz) != nullptr;
        std::lock_guard<std::mutex> lock(g.mtx);
        ProbeInfo pi;
        pi.valid      = true;
        pi.cx         = pcx;
        pi.cz         = pcz;
        pi.loaded     = loaded;
        pi.generation = ++g.probeGen;
        g.probeInfo   = pi;
    }

    // 群系写后延迟复核（仅在空闲时运行；不阻塞作业）
    processBiomeRechecks();

    if (gJob.kind == JobKind::None) {
        Job j;
        {
            std::lock_guard<std::mutex> lock(g.mtx);
            if (g.pending.empty()) return;
            j = std::move(g.pending.front());
            g.pending.pop_front();
        }
        gJob = std::move(j);
        setRunning(gJob);
        diag::log("ChunkOps: start [%s]", gJob.label.c_str());
    }

    Clock::time_point deadline = Clock::now() + kTickBudget;
    bool              done     = false;
    try {
        done = stepJob(gJob, deadline);
    } catch (...) {
        gJob.error  = true;
        gJob.result = "内部异常（作业中止）";
        done        = true;
    }

    if (done) {
        Status st = status();
        {
            std::lock_guard<std::mutex> lock(g.mtx);
            g.status.running  = false;
            g.status.progress = 1.0f;
            g.status.message  = gJob.result;
            g.status.error    = gJob.error;
            g.status.serial   = ++g.serial;
        }
        diag::log("ChunkOps: %s [%s]: %s", gJob.error ? "FAIL" : "DONE", gJob.label.c_str(), gJob.result.c_str());
        gJob = Job{};
        return;
    }

    float prog = 0.0f;
    if (gJob.total > 0 && gJob.phase >= 2) {
        prog = static_cast<float>(static_cast<double>(gJob.cursor) / static_cast<double>(gJob.total));
    }
    std::lock_guard<std::mutex> lock(g.mtx);
    g.status.progress = std::clamp(prog, 0.0f, 0.99f);
}

} // namespace bedieditor::ops
