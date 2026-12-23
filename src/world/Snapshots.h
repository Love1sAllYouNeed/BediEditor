#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace bedieditor::snap {

// 方块信息快照（游戏线程采集，UI 线程只读）
struct BlockInfo {
    bool        valid          = false;
    int         x = 0, y = 0, z = 0;
    std::string blockName;
    std::string biomeName;
    bool        hasBlockEntity = false;
    std::string nbt;
    uint64_t    generation     = 0;
};

struct EntityInfo {
    uint64_t    runtimeId = 0;
    std::string typeName;
    std::string nameTag;
    float       x = 0.0f, y = 0.0f, z = 0.0f;
    float       dist     = 0.0f;
    bool        isPlayer = false;
};

struct EntityNbtInfo {
    uint64_t    runtimeId = 0;
    bool        valid     = false;
    std::string nbt;
    uint64_t    generation = 0;
};

struct LocalPlayerInfo {
    bool        valid     = false;
    uint64_t    runtimeId = 0;
    std::string name;
    float       x = 0.0f, y = 0.0f, z = 0.0f;
    int         dim   = 0;
    float       health = 0.0f;
    float       food   = 0.0f;
};

struct CrosshairInfo {
    bool     valid      = false;
    int      x = 0, y = 0, z = 0;
    uint64_t generation = 0;
};

// ---- 请求（UI 线程调用）----
void requestBlock(int x, int y, int z);
void requestEntityList();
void requestEntityNbt(uint64_t runtimeId);
void requestLocalPlayer();
void requestCrosshair();

// ---- 客户端线程每帧调用（PlayerHook）：客户端侧数据（方块名/群系、准星）----
void sync();
// ---- 服务端线程每帧调用（ServerLevelTickEvent）：服务端数据（方块实体 NBT、实体、玩家）----
void syncServer();

// ---- 读取快照（任意线程）----
BlockInfo              block();
std::vector<EntityInfo> entities();
EntityNbtInfo          entityNbt();
LocalPlayerInfo        localPlayer();
CrosshairInfo          crosshair();
bool                   singlePlayer(); // 内嵌服务端是否存在（单人世界可编辑）

} // namespace bedieditor::snap
