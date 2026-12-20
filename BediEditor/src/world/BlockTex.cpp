#include "world/BlockTex.h"

#include "diag/Log.h"
#include "world/WorldData.h"

#include <mc/client/renderer/block/BlockGraphics.h>
#include <mc/client/renderer/texture/TextureUVCoordinateSet.h>
#include <mc/common/FacingID.h>
#include <mc/deps/core/file/PathView.h>
#include <mc/deps/core/resource/ResourceLocation.h>
#include <mc/resources/ResourcePackManager.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>

namespace bedieditor::tex {
namespace {

constexpr int kLoadsPerFrame = 8; // 每帧最多解码的贴图数（首次进入新区域时逐步补齐）

int                                       sLoadsLeft = kLoadsPerFrame;
std::unordered_map<uint64_t, std::string> sBlockPaths;   // 方块状态哈希 → 顶面贴图路径（空 = 无）
std::unordered_map<std::string, uint32_t> sPathColors;   // 贴图路径 → ARGB 平均色（0 = 读取失败）
int                                       sLoadedLogged = 0;
int                                       sMissingLogged = 0;
int                                       sTexturesLoaded = 0;

uint32_t averageImage(stbi_uc const* rgba, int width, int height) {
    // 按 alpha 加权：镂空像素（树叶/玻璃边）不拉暗平均色
    double r = 0.0, g = 0.0, b = 0.0, weight = 0.0;
    size_t const n = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < n; ++i) {
        stbi_uc const* p = rgba + i * 4;
        double        a = static_cast<double>(p[3]) / 255.0;
        r += p[0] * a;
        g += p[1] * a;
        b += p[2] * a;
        weight += a;
    }
    if (weight < 0.5) return 0;
    auto channel = [&](double v) {
        return static_cast<uint32_t>(std::lround(std::clamp(v / weight, 0.0, 255.0)));
    };
    return 0xFF000000u | (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

std::string resolvePath(Block const& block) {
    auto const* graphics = BlockGraphics::getForBlock(block);
    if (!graphics) return {};
    auto const& uv = graphics->getTexture(
        static_cast<uint64_t>(FacingID::Up),
        block.getBlockType().getVariant(block)
    );
    std::string const& path = uv.sourceFileLocation->mPath->value;
    if (path.empty()) return {};
    if (path.find("missing") != std::string::npos) return {};
    return path;
}

// 从资源包栈直接读贴图并解码求平均（不走 TextureGroup 缓存，换资源包后不会读到旧图）
uint32_t loadAverage(std::string const& path) {
    auto* client = world().client;
    if (!client) return 0;
    auto& packs = client->getResourcePackManager();
    static std::array<std::string, 4> const exts{".png", ".tga", ".jpg", ".jpeg"};
    std::string bytes;
    if (!packs.load(ResourceLocation(Core::PathView(std::string(path))), bytes, exts) || bytes.empty()) {
        if (++sMissingLogged <= 6) diag::log("TexColor: cannot read %s", path.c_str());
        return 0;
    }
    int            w = 0, h = 0, ch = 0;
    unsigned char* px = stbi_load_from_memory(
        reinterpret_cast<stbi_uc const*>(bytes.data()),
        static_cast<int>(bytes.size()),
        &w,
        &h,
        &ch,
        4
    );
    if (!px || w <= 0 || h <= 0) {
        if (px) stbi_image_free(px);
        if (++sMissingLogged <= 6) diag::log("TexColor: decode failed %s", path.c_str());
        return 0;
    }
    uint32_t const argb = averageImage(px, w, h);
    stbi_image_free(px);
    ++sTexturesLoaded;
    if (++sLoadedLogged <= 10) {
        diag::log(
            "TexColor: %s %dx%d -> rgb(%d,%d,%d)",
            path.c_str(),
            w,
            h,
            static_cast<int>((argb >> 16) & 0xFF),
            static_cast<int>((argb >> 8) & 0xFF),
            static_cast<int>(argb & 0xFF)
        );
    }
    return argb;
}

mce::Color colorFromArgb(uint32_t argb) {
    return mce::Color(
        static_cast<float>((argb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((argb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(argb & 0xFF) / 255.0f,
        1.0f
    );
}

} // namespace

void frameReset() {
    sLoadsLeft = kLoadsPerFrame;
}

void clearCache() {
    sBlockPaths.clear();
    sPathColors.clear();
    sLoadedLogged = 0;
    sMissingLogged = 0;
    sTexturesLoaded = 0;
    sLoadsLeft = kLoadsPerFrame;
}

void logSummary() {
    diag::log(
        "TexColor: summary: block states=%zu, textures=%zu, loaded=%d",
        sBlockPaths.size(),
        sPathColors.size(),
        sTexturesLoaded
    );
}

Result blockTopColor(Block const& block) {
    if (!world().client) return Result{Status::Missing, {}};

    uint64_t const key = block.mSerializationIdHash;
    std::string    path;
    auto           pit = sBlockPaths.find(key);
    if (pit == sBlockPaths.end()) {
        path = resolvePath(block);
        sBlockPaths.emplace(key, path);
        if (path.empty()) {
            if (++sMissingLogged <= 6) diag::log("TexColor: no texture for %s", block.getTypeName().c_str());
            return Result{Status::Missing, {}};
        }
    } else {
        path = pit->second;
    }
    if (path.empty()) return Result{Status::Missing, {}};

    auto cit = sPathColors.find(path);
    if (cit != sPathColors.end()) {
        if (cit->second == 0) return Result{Status::Missing, {}};
        return Result{Status::Ok, colorFromArgb(cit->second)};
    }
    if (sLoadsLeft <= 0) return Result{Status::Pending, {}}; // 本帧预算用完，稍后重扫
    --sLoadsLeft;
    uint32_t const argb = loadAverage(path);
    sPathColors.emplace(path, argb);
    if (argb == 0) return Result{Status::Missing, {}};
    return Result{Status::Ok, colorFromArgb(argb)};
}

} // namespace bedieditor::tex
