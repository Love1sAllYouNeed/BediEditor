#pragma once

#include "world/Selection.h"

#include <cstdint>
#include <string>
#include <vector>

namespace bedieditor::ops {

// ---- HSA（硬编码出生区域 / 结构区域）----
struct HsaBox {
    int x1 = 0, y1 = 0, z1 = 0;
    int x2 = 0, y2 = 0, z2 = 0;
    int type = 1; // 1 下界要塞 / 2 沼泽小屋 / 3 海底神殿 / 5 掠夺者前哨站
};

// 一个待加 HSA 刷怪点的方块位置（x,z 为方块坐标；y 为选中的方块 y）
struct HsaPoint {
    int x = 0, y = 0, z = 0;
};

struct HsaState {
    bool                valid      = false;
    int                 cx = 0, cz = 0, dim = 0;
    std::vector<HsaBox> boxes;
    uint64_t            generation = 0;
};

// ---- 作业状态（UI 轮询）----
struct Status {
    bool        running     = false;
    std::string label;
    float       progress    = 0.0f;
    std::string message;
    bool        error       = false;
    uint64_t    serial      = 0; // 每次作业结束递增
};

// ---- 请求（UI 线程调用；在游戏线程 process() 中执行）----

// 结构：导出矩形区域（含 y 范围）为 mods/BediEditor/structures/<name>.mcstructure
void requestStructureExport(int x1, int y1, int z1, int x2, int y2, int z2, std::string name);
// 结构：导入 .mcstructure 到 origin（最小角）；withEntities 是否生成实体
void requestStructureImport(std::string file, int ox, int oy, int oz, bool withEntities);

// 区块：复制 source 区块（16×16 全高）到剪贴板
void requestChunkCopy(int cx, int cz, int dim);
// 区块：把剪贴板粘贴到 target 区块（同维度）。withHsa=true 时同时把源区块的 HSA 按“区块内相对坐标不变”
// 搬到目标区块（替换目标区块原有 HSA；旧剪贴板文件无 HSA 信息时不改动目标 HSA）。
void requestChunkPaste(int tx, int tz, int dim, bool withEntities, bool withHsa = true);
// 区块：剪贴板与文件互转（mods/BediEditor/chunks/<name>.bedichunk）
void requestClipboardSave(std::string name);
void requestClipboardLoad(std::string name);

// HSA：读取 / 保存（读取走 LevelDB 的 HardCodedSpawnAreas 键；保存写 LevelDB，已加载区块同时同步内存并 store）
void requestHsaRead(int cx, int cz, int dim);
void requestHsaSave(int cx, int cz, int dim, std::vector<HsaBox> boxes);

// HSA：批量给选区覆盖的每个已加载区块放一个“整区块”盒子。
// 刷新点 = 区块中心列（本地 8,8）地表上方一格；盒子 X/Z 为整区块，Y = 刷新点 ± half（以刷新点为中心）。
// replaceExisting=true 时先清空该区块原有 HSA
void requestHsaBatchAdd(int x1, int z1, int x2, int z2, int dim, int type, bool replaceExisting);
// HSA：在指定方块处新增一个刷怪点盒子。
// 刷新点 = 方块 (x, y+yOff, z)（默认 yOff=1，即选中方块顶面西北角）；盒子为边长 2*half 的立方体、以刷新点为中心
// （游戏按“盒子中心 X/Z 列、盒子 Y 范围内最高的可生成位置”作为刷新点）
void requestHsaAddAt(int x, int y, int z, int halfSize, int yOff, int dim, int type);
// HSA：对多个方块位置批量新增刷怪点（地图 Ctrl+右键多选）；规则同 requestHsaAddAt，
// 按区块分组追加到各自区块的 HSA 列表（LevelDB 57 号键）
void requestHsaAddAtMany(std::vector<HsaPoint> const& points, int halfSize, int yOff, int dim, int type);

// HSA：扫描附近区块，找出哪些区块带有 HSA（提示用户去读那个区块）
struct HsaChunkHit {
    int cx = 0, cz = 0;
    int boxes = 0;
};
void                    requestHsaScan(int cx, int cz, int dim, int radius);
std::vector<HsaChunkHit> hsaScan();
uint64_t                hsaScanGeneration();

// ---- 群系编辑 ----
struct BiomeInfo {
    int         id    = 0;
    std::string name;  // 去掉 minecraft: 前缀
    uint32_t    color = 0; // 草地染色（ImGui ImU32）
};
// 群系列表（服务端线程从 BiomeRegistry 读取；空 = 尚未读取）
std::vector<BiomeInfo> biomeList();
std::string            biomeName(int id);

struct BiomeProbe {
    bool        valid   = false;
    int         x = 0, y = 0, z = 0;
    int         biomeId = -1;
    std::string name;
    uint64_t    generation = 0;
};
// 读取某方块位置的群系（仅已加载区块）
void       requestBiomeProbe(int x, int y, int z, int dim);
BiomeProbe biomeProbe();

// 群系填充：按选区（加/减矩形）把覆盖的列（整列所有 Y）改为 biomeId。
// 已加载区块：游戏内存修改（LevelChunk::_setBiome）+ 直接写回 LevelDB 的 Data3D / Data2D 并回读校验
//   （saveLiveChunk 实测不落盘群系；DB 尚无 Data3D 的新生成区块用内存 serializeBiomes 现场生成 Data3D 写入；
//   空子区块 0xFF 归一化为真实群系（调色板混 255 会被加载器拒绝）；并做延迟复核防止游戏并发保存覆盖）；
// 未加载区块（includeUnloaded=true）：直接改写 LevelDB 的 Data3D / Data2D 群系数据。
void requestBiomeFill(std::vector<SelOp> const& ops, int biomeId, int dim, bool includeUnloaded);

// ---- 区块是否已加载（UI 提示用）----
struct ProbeInfo {
    bool     valid      = false;
    int      cx = 0, cz = 0;
    bool     loaded     = false;
    uint64_t generation = 0;
};
// 请求探测某区块是否已在服务端加载（只有已加载区块才能复制/粘贴/HSA 编辑）
void requestProbe(int cx, int cz, int dim);
ProbeInfo probe();

// ---- 查询（UI 线程）----
Status                   status();
HsaState                 hsa();
bool                     clipboardValid();
std::string              clipboardInfo();
std::vector<std::string> listStructures(); // 文件名（不含路径）
std::vector<std::string> listChunkFiles(); // 文件名（不含路径）
bool                     busy();

// 「已修改，退出重进后生效」提示（HSA / 群系写入成功后设置；离开世界或手动确认时清空）
std::string reloadHint();
void        clearReloadHint();

// ---- 游戏线程每帧调用（PlayerHook）----
void process();

} // namespace bedieditor::ops
