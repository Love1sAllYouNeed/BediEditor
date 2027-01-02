#include "ui/GameAssets.h"

#include "diag/Log.h"
#include "helper/DX11Hook.h"
#include "world/WorldData.h"

#include <mc/client/renderer/block/BlockGraphics.h>
#include <mc/client/world/level/biome/biome_color_sampling/TessellationPolicy.h>
#include <mc/client/renderer/texture/TextureUVCoordinateSet.h>
#include <mc/common/FacingID.h>
#include <mc/deps/core/file/PathView.h>
#include <mc/deps/core/resource/ResourceLocation.h>
#include <mc/deps/core/string/HashedString.h>
#include <mc/locale/I18n.h>
#include <mc/locale/Localization.h>
#include <mc/resources/ResourcePackManager.h>
#include <mc/world/level/block/Block.h>

#include <nlohmann/json.hpp>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace bedieditor::assets {
namespace {

#include "ItemIconAliases.inc"
#include "EntityHeadImages.inc"
#include "RenderImages.inc"
#include "BlockAliases.inc"

char const* findItemIconAlias(std::string const& shortName) {
    for (size_t i = 0; i < kItemIconAliasCount; ++i) {
        if (shortName == kItemIconAliases[i].id) return kItemIconAliases[i].tex;
    }
    return nullptr;
}

struct TexEntry {
    ID3D11ShaderResourceView* srv    = nullptr;
    int                       w      = 0;
    int                       h      = 0;
    bool                      tried  = false; // 已尝试（tried && !srv = 失败）
};

constexpr int kDecodesPerFrame = 10;
int           sBudget          = kDecodesPerFrame;
bool          sProbed          = false;
std::filesystem::path sModDir;

std::unordered_map<std::string, TexEntry> sTexCache;      // key -> GPU 纹理
std::unordered_map<ID3D11ShaderResourceView*, ImVec2> sSrvSize; // srv -> 原始像素尺寸（iconNaturalSize O(1)）
std::unordered_map<std::string, std::string> sItemTexPath; // item short -> texture path (from item_texture.json)
bool          sItemTexMapTried = false;
bool          sItemTexMapOk    = false;
std::vector<std::string> sMissingLogged;

// ---- 内置表 ----
#if __has_include("GameIdTables.inc")
#include "GameIdTables.inc"
#else
static IdEntry const kItemIdTable[1]   = {};
static IdEntry const kBlockIdTable[1]  = {};
static IdEntry const kEntityIdTable[1] = {};
static size_t const kItemIdCount = 0, kBlockIdCount = 0, kEntityIdCount = 0;
#endif

#if __has_include("EntityImages.inc")
struct EntityImageEntry { char const* id; char const* stem; };
#include "EntityImages.inc"
#else
struct EntityImageEntry { char const* id; char const* stem; };
static EntityImageEntry const kEntityImageTable[1] = {};
static size_t const kEntityImageCount = 0;
#endif

std::vector<IdEntry> buildTable(IdEntry const* arr, size_t n) {
    std::vector<IdEntry> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (!arr[i].id.empty()) out.push_back(IdEntry{arr[i].id, arr[i].zh});
    }
    return out;
}

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimCopy(std::string s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string snakeCase(std::string const& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (std::isupper(c) && i > 0 && s[i - 1] != '_') out.push_back('_');
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

void logMissingOnce(std::string const& key) {
    if (std::find(sMissingLogged.begin(), sMissingLogged.end(), key) != sMissingLogged.end()) return;
    if (sMissingLogged.size() < 80) sMissingLogged.push_back(key);
    diag::log("Assets: missing %s", key.c_str());
}

// ---- 资源包 / 文件读取 ----
bool loadPackBytes(std::string const& pathNoExt, std::initializer_list<char const*> exts, std::string& out) {
    auto* client = world().client;
    if (!client) return false;
    try {
        auto& packs = client->getResourcePackManager();
        std::vector<std::string> extList;
        for (auto const* e : exts) extList.emplace_back(e);
        if (!packs.load(ResourceLocation(Core::PathView(std::string(pathNoExt))), out, extList) || out.empty()) return false;
        return true;
    } catch (...) {
        return false;
    }
}

// 读贴图类资源：路径不带扩展名时按常见图片扩展名尝试（与 BlockTex 相同方式）。
bool loadPackImage(std::string const& pathNoExt, std::string& out) {
    auto* client = world().client;
    if (!client) return false;
    try {
        auto& packs = client->getResourcePackManager();
        static std::array<std::string, 5> const exts{".png", ".tga", ".jpg", ".jpeg", ""};
        if (!packs.load(ResourceLocation(Core::PathView(std::string(pathNoExt))), out, exts) || out.empty()) return false;
        return true;
    } catch (...) {
        return false;
    }
}

bool readDiskFile(std::filesystem::path const& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    auto sz = f.tellg();
    if (sz <= 0 || sz > 32 * 1024 * 1024) return false;
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    f.read(out.data(), sz);
    return static_cast<bool>(f);
}

bool decodeImage(std::string const& bytes, std::vector<unsigned char>& rgba, int& w, int& h) {
    int ch = 0;
    unsigned char* px = stbi_load_from_memory(
        reinterpret_cast<stbi_uc const*>(bytes.data()),
        static_cast<int>(bytes.size()),
        &w,
        &h,
        &ch,
        4
    );
    if (!px || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        if (px) stbi_image_free(px);
        return false;
    }
    rgba.assign(px, px + static_cast<size_t>(w) * h * 4);
    stbi_image_free(px);
    return true;
}

bool uploadTexture(int w, int h, std::vector<unsigned char> const& rgba, TexEntry& e) {
    ID3D11Device* dev = DX11Hook::getDevice();
    if (!dev) return false;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width              = static_cast<UINT>(w);
    desc.Height             = static_cast<UINT>(h);
    desc.MipLevels          = 1;
    desc.ArraySize          = 1;
    desc.Format             = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count   = 1;
    desc.Usage              = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags          = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem     = rgba.data();
    init.SysMemPitch = static_cast<UINT>(w * 4);
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(dev->CreateTexture2D(&desc, &init, &tex)) || !tex) return false;
    ID3D11ShaderResourceView* srv = nullptr;
    HRESULT hr = dev->CreateShaderResourceView(tex, nullptr, &srv);
    tex->Release();
    if (FAILED(hr) || !srv) return false;
    e.srv = srv;
    e.w   = w;
    e.h   = h;
    sSrvSize[srv] = ImVec2(static_cast<float>(w), static_cast<float>(h));
    return true;
}

bool loadTextureFromPack(std::string const& pathNoExt, TexEntry& e) {
    std::string bytes;
    if (!loadPackImage(pathNoExt, bytes)) return false;
    std::vector<unsigned char> rgba;
    int w = 0, h = 0;
    if (!decodeImage(bytes, rgba, w, h)) return false;
    return uploadTexture(w, h, rgba, e);
}

// ---- 物品贴图映射（textures/item_texture.json）----
void ensureItemTextureMap() {
    if (sItemTexMapTried) return;
    sItemTexMapTried = true;
    static std::array<std::string, 1> const exts{".json"};
    std::string bytes;
    if (!loadPackBytes("textures/item_texture", {".json"}, bytes)) {
        diag::log("Assets: item_texture.json not readable from active resource stack");
        return;
    }
    try {
        auto j = nlohmann::json::parse(bytes);
        auto it = j.find("texture_data");
        if (it == j.end() || !it->is_object()) {
            diag::log("Assets: item_texture.json has no texture_data (%zu bytes)", bytes.size());
            return;
        }
        for (auto const& [k, v] : it->items()) {
            std::string path;
            if (v.is_object()) {
                auto t = v.find("textures");
                if (t != v.end()) {
                    if (t->is_string()) path = t->get<std::string>();
                    else if (t->is_array() && !t->empty() && (*t)[0].is_string()) path = (*t)[0].get<std::string>();
                }
            }
            if (!path.empty()) sItemTexPath.emplace(lowerCopy(k), path);
        }
        sItemTexMapOk = !sItemTexPath.empty();
        diag::log("Assets: item_texture.json loaded: %zu keys", sItemTexPath.size());
    } catch (std::exception const& ex) {
        diag::log("Assets: item_texture.json parse failed: %s", ex.what());
    }
}

std::string itemTextureCandidate(std::string const& shortName) {
    ensureItemTextureMap();
    auto it = sItemTexPath.find(lowerCopy(shortName));
    if (it != sItemTexPath.end()) return it->second;
    // 常见别名
    static std::unordered_map<std::string, std::string> const aliases{
        {"redstone", "textures/items/redstone_dust"},
        {"book", "textures/items/book_writable"},
        {"writable_book", "textures/items/book_writable"},
        {"written_book", "textures/items/book_written"},
        {"map", "textures/items/map_empty"},
        {"filled_map", "textures/items/map_filled"},
        {"potion", "textures/items/potion"},
        {"splash_potion", "textures/items/splash_potion"},
        {"lingering_potion", "textures/items/lingering_potion"},
        {"dye", "textures/items/dye_powder_white"},
    };
    auto ai = aliases.find(shortName);
    if (ai != aliases.end()) return ai->second;
    return "textures/items/" + shortName;
}

// ---- 方块贴图 / 等距预览 ----
struct RgbaImage {
    int                        w = 0, h = 0;
    std::vector<unsigned char> px;
    bool valid() const { return w > 0 && h > 0 && px.size() == static_cast<size_t>(w) * h * 4; }
};

bool loadBlockFace(Block const& block, FacingID face, RgbaImage& out) {
    auto const* graphics = BlockGraphics::getForBlock(block);
    if (!graphics) return false;
    try {
        auto const& uv = graphics->getTexture(static_cast<uint64_t>(face), block.getBlockType().getVariant(block));
        std::string const declared = uv.sourceFileLocation->mPath->value;
        if (declared.empty()) return false;
        // 资源包可能把贴图放在与 BlockGraphics 声明路径不同的目录（如 anvil：声明 textures/blocks/redstone/anvil_*，
        // 某个子包则是 textures/blocks/anvil_*；反之亦然）。依次尝试声明路径与常见目录/文件名变体。
        std::vector<std::string> paths;
        auto add = [&paths](std::string p) {
            if (!p.empty() && std::find(paths.begin(), paths.end(), p) == paths.end()) paths.push_back(std::move(p));
        };
        add(declared);
        auto const slash = declared.find_last_of('/');
        std::string const base = (slash == std::string::npos) ? declared : declared.substr(slash + 1);
        add("textures/blocks/" + base);
        add("textures/blocks/redstone/" + base);
        constexpr char const* kBlocks = "textures/blocks/";
        constexpr char const* kRed    = "textures/blocks/redstone/";
        if (declared.rfind(kRed, 0) == 0) add(std::string(kBlocks) + declared.substr(std::strlen(kRed)));
        else if (declared.rfind(kBlocks, 0) == 0) add(std::string(kRed) + declared.substr(std::strlen(kBlocks)));
        // 旧版 _damaged_N 后缀回退到基础名 / 基础名补上 _damaged_0
        auto stripDamaged = [](std::string const& n) {
            static std::string const kDamaged = "_damaged_";
            auto const pos = n.rfind(kDamaged);
            return pos == std::string::npos ? n : n.substr(0, pos);
        };
        std::string const baseNoDmg = stripDamaged(base);
        if (baseNoDmg != base) {
            add("textures/blocks/" + baseNoDmg);
            add("textures/blocks/redstone/" + baseNoDmg);
        } else {
            add("textures/blocks/" + base + "_damaged_0");
            add("textures/blocks/redstone/" + base + "_damaged_0");
        }
        std::string bytes;
        for (auto const& path : paths) {
            bytes.clear();
            if (!loadPackImage(path, bytes)) continue;
            int w = 0, h = 0;
            if (!decodeImage(bytes, out.px, w, h)) continue;
            out.w = w;
            out.h = h;
            return true;
        }
        return false;
    } catch (...) {
        return false;
    }
    return false;
}

struct Pt {
    float x, y;
};
struct FaceGeo {
    Pt p0, ax, ay; // P = p0 + u*ax + v*ay, u,v in [0,1]
};
bool pointInFace(FaceGeo const& f, float x, float y, float& u, float& v) {
    float const det = f.ax.x * f.ay.y - f.ax.y * f.ay.x;
    if (std::fabs(det) < 1e-6f) return false;
    float const dx = x - f.p0.x, dy = y - f.p0.y;
    u = (dx * f.ay.y - dy * f.ay.x) / det;
    v = (f.ax.x * dy - f.ax.y * dx) / det;
    return u >= -0.002f && u <= 1.002f && v >= -0.002f && v <= 1.002f;
}
void sampleBilinear(RgbaImage const& img, float u, float v, float& r, float& g, float& b, float& a) {
    u = std::clamp(u, 0.0f, 0.9999f);
    v = std::clamp(v, 0.0f, 0.9999f);
    float const fx = u * img.w - 0.5f, fy = v * img.h - 0.5f;
    int const   x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    float const tx = fx - x0, ty = fy - y0;
    auto        at = [&](int x, int y) -> unsigned char const* {
        x = std::clamp(x, 0, img.w - 1);
        y = std::clamp(y, 0, img.h - 1);
        return &img.px[(static_cast<size_t>(y) * img.w + x) * 4];
    };
    unsigned char const* p00 = at(x0, y0);
    unsigned char const* p10 = at(x0 + 1, y0);
    unsigned char const* p01 = at(x0, y0 + 1);
    unsigned char const* p11 = at(x0 + 1, y0 + 1);
    auto mix = [&](int c) {
        return (p00[c] * (1 - tx) + p10[c] * tx) * (1 - ty) + (p01[c] * (1 - tx) + p11[c] * tx) * ty;
    };
    r = mix(0);
    g = mix(1);
    b = mix(2);
    a = mix(3);
}

bool usableTintColor(mce::Color const& c) {
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && (c.r + c.g + c.b) > 0.03f;
}

mce::Color tintFromArgb(int argb) {
    auto part = [argb](int shift) { return static_cast<float>((argb >> shift) & 0xFF) / 255.0f; };
    return mce::Color(part(16), part(8), part(0), 1.0f);
}

// 取方块群系染色（草 / 树叶 / 水等）：优先当前世界玩家所在群系；不在世界或失败时用平原默认值。
// 资源包常把草叶贴图做成灰度图，游戏内再乘染色；图标若直接显示灰度图就会发灰（1.26.60 用户反馈草方块材质不对的原因）。
bool iconTintColor(Block const& block, mce::Color& out) {
    TintMethod const tm = block.getBlockType().mTintMethod;
    if (tm == TintMethod::None || tm == TintMethod::RedStoneWire || tm >= TintMethod::Size) return false;
    try {
        if (auto* src = currentRegion(); src && world().inWorld) {
            BlockPos const pos(
                static_cast<int>(std::floor(world().playerX)),
                static_cast<int>(std::floor(world().playerY)),
                static_cast<int>(std::floor(world().playerZ))
            );
            mce::Color t = BiomeColorSampling::getTessellationPolicy(tm).get(block, *src, pos, nullptr);
            if (usableTintColor(t)) {
                out = t;
                return true;
            }
            int sample = 0;
            auto const& biome = src->getBiome(pos);
            switch (tm) {
            case TintMethod::Grass: sample = BiomeColorSampling::getMapGrassColor(biome, pos); break;
            case TintMethod::DefaultFoliage: sample = BiomeColorSampling::getMapDefaultFoliageColor(biome, pos); break;
            case TintMethod::BirchFoliage: sample = BiomeColorSampling::getMapBirchFoliageColor(biome, pos); break;
            case TintMethod::EvergreenFoliage: sample = BiomeColorSampling::getMapEvergreenFoliageColor(biome, pos); break;
            case TintMethod::DryFoliage: sample = BiomeColorSampling::getMapDryFoliageColor(biome, pos); break;
            case TintMethod::Water: sample = BiomeColorSampling::getWaterColor(biome, pos); break;
            default: break;
            }
            if (sample != 0) {
                t = tintFromArgb(sample);
                if (usableTintColor(t)) {
                    out = t;
                    return true;
                }
            }
        }
    } catch (...) {
    }
    switch (tm) {
    case TintMethod::Grass: out = mce::Color(0.57f, 0.74f, 0.35f, 1.0f); break;
    case TintMethod::DefaultFoliage: out = mce::Color(0.36f, 0.68f, 0.21f, 1.0f); break;
    case TintMethod::BirchFoliage: out = mce::Color(0.50f, 0.65f, 0.30f, 1.0f); break;
    case TintMethod::EvergreenFoliage: out = mce::Color(0.38f, 0.60f, 0.25f, 1.0f); break;
    case TintMethod::DryFoliage: out = mce::Color(0.45f, 0.40f, 0.20f, 1.0f); break;
    case TintMethod::Water: out = mce::Color(0.20f, 0.40f, 0.80f, 1.0f); break;
    case TintMethod::Stem: out = mce::Color(0.71f, 0.60f, 0.35f, 1.0f); break;
    default: return false;
    }
    return true;
}

float opaqueRatio(RgbaImage const& img) {
    if (!img.valid()) return 0.0f;
    size_t n = 0;
    for (size_t i = 3; i < img.px.size(); i += 4) {
        if (img.px[i] > 128) ++n;
    }
    return static_cast<float>(n) / static_cast<float>(static_cast<size_t>(img.w) * img.h);
}

void tintImage(RgbaImage& img, mce::Color const& t) {
    if (!img.valid()) return;
    float const tr = std::clamp(t.r, 0.0f, 1.0f);
    float const tg = std::clamp(t.g, 0.0f, 1.0f);
    float const tb = std::clamp(t.b, 0.0f, 1.0f);
    for (size_t i = 0; i + 3 < img.px.size(); i += 4) {
        img.px[i]     = static_cast<unsigned char>(std::clamp(img.px[i] * tr, 0.0f, 255.0f));
        img.px[i + 1] = static_cast<unsigned char>(std::clamp(img.px[i + 1] * tg, 0.0f, 255.0f));
        img.px[i + 2] = static_cast<unsigned char>(std::clamp(img.px[i + 2] * tb, 0.0f, 255.0f));
    }
}

// 把 overlay（如草方块侧面的草边 TGA，大部分像素透明）叠到 base（如泥土）上
void compositeOver(RgbaImage& overlay, RgbaImage const& base) {
    if (!overlay.valid() || !base.valid()) return;
    for (int y = 0; y < overlay.h; ++y) {
        for (int x = 0; x < overlay.w; ++x) {
            size_t const oi = (static_cast<size_t>(y) * overlay.w + x) * 4;
            int const bx = std::clamp(x * base.w / overlay.w, 0, base.w - 1);
            int const by = std::clamp(y * base.h / overlay.h, 0, base.h - 1);
            size_t const bi = (static_cast<size_t>(by) * base.w + bx) * 4;
            float const a = overlay.px[oi + 3] / 255.0f;
            if (a <= 0.0f) {
                for (int c = 0; c < 4; ++c) overlay.px[oi + c] = base.px[bi + c];
                continue;
            }
            for (int c = 0; c < 3; ++c) {
                overlay.px[oi + c] = static_cast<unsigned char>(std::clamp(overlay.px[oi + c] * a + base.px[bi + c] * (1.0f - a), 0.0f, 255.0f));
            }
            overlay.px[oi + 3] = static_cast<unsigned char>(std::clamp(a * 255.0f + base.px[bi + 3] * (1.0f - a), 0.0f, 255.0f));
        }
    }
}

bool buildFlatIcon(RgbaImage const& src, std::vector<unsigned char>& out, int& ow, int& oh) {
    if (!src.valid()) return false;
    constexpr int kS = 64;
    constexpr int kM = 4;
    out.assign(static_cast<size_t>(kS) * kS * 4, 0);
    float const scale = std::min(static_cast<float>(kS - 2 * kM) / static_cast<float>(src.w),
                                 static_cast<float>(kS - 2 * kM) / static_cast<float>(src.h));
    float const dw = src.w * scale;
    float const dh = src.h * scale;
    float const ox = (kS - dw) * 0.5f;
    float const oy = (kS - dh) * 0.5f;
    for (int y = 0; y < kS; ++y) {
        for (int x = 0; x < kS; ++x) {
            float const fx = (x + 0.5f - ox) / scale;
            float const fy = (y + 0.5f - oy) / scale;
            if (fx < 0.0f || fy < 0.0f || fx >= src.w || fy >= src.h) continue;
            int const ix = static_cast<int>(fx);
            int const iy = static_cast<int>(fy);
            size_t const si = (static_cast<size_t>(iy) * src.w + ix) * 4;
            size_t const di = (static_cast<size_t>(y) * kS + x) * 4;
            for (int c = 0; c < 4; ++c) out[di + c] = src.px[si + c];
        }
    }
    ow = kS;
    oh = kS;
    return true;
}

bool buildBlockIcon(Block const& block, std::vector<unsigned char>& out, int& ow, int& oh) {
    RgbaImage top, left, right, down;
    bool haveTop   = loadBlockFace(block, FacingID::Up, top);
    bool haveLeft  = loadBlockFace(block, FacingID::East, left);
    bool haveRight = loadBlockFace(block, FacingID::North, right);
    loadBlockFace(block, FacingID::Down, down);
    if (!haveTop && !haveLeft && !haveRight) return false;
    if (!haveTop) top = left.valid() ? left : right;
    if (!haveLeft) left = haveTop ? top : right;
    if (!haveRight) right = haveTop ? top : left;
    if (!top.valid() || !left.valid() || !right.valid()) return false;

    // ---- 群系染色 + 草方块侧面叠加 + 十字/平面植物图标 ----
    // 1.26.60 的资源包把草 / 树叶等贴图做成灰度图，由游戏按群系乘色；图标必须同样染色。
    // 草方块侧面可能是「草边 overlay（TGA，半透明）+ 泥土底」两层，需要先染色 overlay 再叠到泥土上。
    mce::Color   tint(1.0f, 1.0f, 1.0f, 1.0f);
    bool         hasTint   = iconTintColor(block, tint);
    float const  covTop    = opaqueRatio(top);
    float const  covLeft   = opaqueRatio(left);
    float const  covRight  = opaqueRatio(right);
    bool const   flatPlant = covTop > 0.0f && covTop < 0.55f && covLeft < 0.55f && covRight < 0.55f;
    if (flatPlant) {
        RgbaImage img = top;
        if (hasTint) tintImage(img, tint);
        return buildFlatIcon(img, out, ow, oh);
    }
    bool const isGrassBlock = block.getTypeName() == "minecraft:grass_block" || block.getTypeName() == "minecraft:grass";
    if (hasTint) {
        tintImage(top, tint);
        auto prepSide = [&](RgbaImage& img) {
            if (!img.valid()) return;
            float const cov = opaqueRatio(img);
            if (isGrassBlock) {
                if (cov < 0.55f && down.valid()) {
                    // 草边 overlay：染色后叠到泥土底（泥土不染色）
                    tintImage(img, tint);
                    compositeOver(img, down);
                }
                // 草方块的不透明侧面（预着色贴图）保持原色，避免把泥土染绿
            } else {
                // 树叶 / 水等整体染色
                tintImage(img, tint);
            }
        };
        prepSide(left);
        prepSide(right);
    } else if (isGrassBlock) {
        auto prepSide = [&](RgbaImage& img) {
            if (!img.valid()) return;
            if (opaqueRatio(img) < 0.55f && down.valid()) compositeOver(img, down);
        };
        prepSide(left);
        prepSide(right);
    }

    // 64×64 等距方块：顶面菱形 + 左/右侧面
    // 真等轴测方块：高 60（顶面菱形高 30 + 侧面高 30）、宽 52（宽高比 0.867，与等轴测投影一致），
    // 不再画成 1:1 正方形（此前 60×60 会显得偏宽/压扁）。
    constexpr int   kS = 64;
    constexpr float T_x = 32.0f, T_y = 2.0f;
    constexpr float R_x = 58.0f, R_y = 17.0f;
    constexpr float B_x = 32.0f, B_y = 32.0f;
    constexpr float L_x = 6.0f,  L_y = 17.0f;
    constexpr float C_x = 32.0f, C_y = 62.0f;
    constexpr float D_x = 6.0f,  D_y = 47.0f;
    constexpr float E_x = 58.0f, E_y = 47.0f;
    FaceGeo const topF{{T_x, T_y}, {R_x - T_x, R_y - T_y}, {L_x - T_x, L_y - T_y}};
    FaceGeo const leftF{{L_x, L_y}, {B_x - L_x, B_y - L_y}, {D_x - L_x, D_y - L_y}};
    FaceGeo const rightF{{B_x, B_y}, {R_x - B_x, R_y - B_y}, {C_x - B_x, C_y - B_y}};
    out.assign(static_cast<size_t>(kS) * kS * 4, 0);
    for (int y = 0; y < kS; ++y) {
        for (int x = 0; x < kS; ++x) {
            float const px = x + 0.5f, py = y + 0.5f;
            float u = 0, v = 0, r = 0, g = 0, b = 0, a = 0, shade = 1.0f;
            RgbaImage const* img = nullptr;
            if (pointInFace(topF, px, py, u, v)) {
                img = &top; shade = 1.0f;
            } else if (pointInFace(leftF, px, py, u, v)) {
                img = &left; shade = 0.74f;
                // 让贴图的上方朝上：u 沿 L→B 为横向，v 沿 L→D 为纵向
            } else if (pointInFace(rightF, px, py, u, v)) {
                img = &right; shade = 0.88f;
            } else {
                continue;
            }
            if (img) {
                sampleBilinear(*img, u, v, r, g, b, a);
            }
            if (a <= 1.0f) continue;
            auto ch = [&](float c) { return static_cast<unsigned char>(std::clamp(c * shade, 0.0f, 255.0f)); };
            unsigned char* dst = &out[(static_cast<size_t>(y) * kS + x) * 4];
            dst[0] = ch(r);
            dst[1] = ch(g);
            dst[2] = ch(b);
            dst[3] = static_cast<unsigned char>(std::clamp(a, 0.0f, 255.0f));
        }
    }
    ow = kS;
    oh = kS;
    return true;
}

// ---- 实体外观图 ----
std::string entityImageStem(std::string const& normId, bool isPlayer) {
    if (isPlayer || normId == "minecraft:player") return "player";
    for (size_t i = 0; i < kEntityImageCount; ++i) {
        if (kEntityImageTable[i].id && normId == kEntityImageTable[i].id) return kEntityImageTable[i].stem ? kEntityImageTable[i].stem : "";
    }
    // 常见别名
    static std::unordered_map<std::string, std::string> const aliasStems{
        {"minecraft:zombie_pigman", "zombified_piglin"},
        {"minecraft:zombified_piglin", "zombified_piglin"},
        {"minecraft:villager_v2", "villager"},
        {"minecraft:zombie_villager_v2", "zombie_villager"},
        {"minecraft:evocation_illager", "evoker"},
        {"minecraft:vindication_illager", "vindicator"},
        {"minecraft:tropical_fish", "tropicalfish"},
        {"minecraft:tropicalfish", "tropicalfish"},
        {"minecraft:player", "player"},
    };
    auto it = aliasStems.find(normId);
    if (it != aliasStems.end()) return it->second;
    return "";
}

std::string entityHeadImageStem(std::string const& normId, bool isPlayer) {
    if (isPlayer || normId == "minecraft:player") return "player";
    for (size_t i = 0; i < kEntityHeadImageCount; ++i) {
        if (kEntityHeadImageTable[i].id && normId == kEntityHeadImageTable[i].id) {
            return kEntityHeadImageTable[i].stem ? kEntityHeadImageTable[i].stem : "";
        }
    }
    return "";
}

bool loadHeadImage(std::string const& headStem, TexEntry& e) {
    if (headStem.empty()) return false;
    std::string bytes;
    if (!readDiskFile(modDir() / "assets" / "entities" / "heads" / (headStem + ".png"), bytes)) return false;
    std::vector<unsigned char> rgba;
    int w = 0, h = 0;
    if (!decodeImage(bytes, rgba, w, h)) return false;
    return uploadTexture(w, h, rgba, e);
}

std::string renderImageStem(std::string const& normId) {
    for (size_t i = 0; i < kRenderImageCount; ++i) {
        if (kRenderImageTable[i].id && normId == kRenderImageTable[i].id) {
            return kRenderImageTable[i].stem ? kRenderImageTable[i].stem : "";
        }
    }
    return "";
}

// 内置 3D 方块 / 缺失物品渲染图（assets/renders/<stem>.png；Minecraft Wiki CC BY-NC-SA 3.0）
bool loadRenderImage(std::string const& stem, TexEntry& e) {
    if (stem.empty()) return false;
    std::string bytes;
    if (!readDiskFile(modDir() / "assets" / "renders" / (stem + ".png"), bytes)) return false;
    std::vector<unsigned char> rgba;
    int w = 0, h = 0;
    if (!decodeImage(bytes, rgba, w, h)) return false;
    return uploadTexture(w, h, rgba, e);
}

// ---- 中文名 ----
std::string runtimeLocaleName(std::string const& key) {
    try {
        auto locale = getI18n().getCurrentLanguage();
        std::string out;
        if (locale->get(key, out, {})) return out;
    } catch (...) {
    }
    return {};
}

// 内置 ID 表（物品/方块/实体）的小写 → 规范 ID 映射；首次使用时构建一次，之后 O(1)
std::unordered_map<std::string, std::string> const& lowerIdMap() {
    static std::unordered_map<std::string, std::string> const kMap = [] {
        std::unordered_map<std::string, std::string> m;
        m.reserve(2048);
        for (auto const* table : {&itemIds(), &blockIds(), &entityIds()}) {
            for (auto const& e : *table) m.emplace(lowerCopy(e.id), e.id);
        }
        // 旧版/别名方块 ID → 1.26.60 规范 ID（如 grass → grass_block、tallgrass → short_grass、leaves → oak_leaves）
        for (size_t i = 0; i < kBlockAliasCount; ++i) {
            if (!kBlockAliases[i].from || !kBlockAliases[i].to) continue;
            // 旧方块 ID 覆盖同名旧物品表条目（如 leaves 属于旧物品表，但 1.26.60 应归一到 oak_leaves）
            m[lowerCopy(kBlockAliases[i].from)] = kBlockAliases[i].to;
        }
        return m;
    }();
    return kMap;
}

std::string findZh(std::vector<IdEntry> const& table, std::string const& normId) {
    // 旧版/别名 ID（1.16.100 前羊肉 ID 等）→ 现行真实 ID
    static std::unordered_map<std::string, std::string> const kZhAliases{
        {"minecraft:muttonraw", "minecraft:mutton"},
        {"minecraft:muttoncooked", "minecraft:cooked_mutton"},
    };
    auto const aliasIt = kZhAliases.find(normId);
    std::string const lookup = (aliasIt != kZhAliases.end()) ? aliasIt->second : normId;
    auto it = std::lower_bound(table.begin(), table.end(), lookup, [](IdEntry const& e, std::string const& v) { return e.id < v; });
    if (it != table.end() && it->id == lookup) return it->zh;
    std::string const lower = lowerCopy(lookup);
    auto const&       map   = lowerIdMap();
    auto              mit   = map.find(lower);
    if (mit != map.end()) {
        auto it2 = std::lower_bound(table.begin(), table.end(), mit->second, [](IdEntry const& e, std::string const& v) { return e.id < v; });
        if (it2 != table.end() && it2->id == mit->second) return it2->zh;
    }
    return {};
}

TexEntry& entryFor(std::string const& key) {
    auto it = sTexCache.find(key);
    if (it == sTexCache.end()) it = sTexCache.emplace(key, TexEntry{}).first;
    return it->second;
}

ID3D11ShaderResourceView* blockIconSrv(std::string const& blockId) {
    std::string const norm = normalizeId(blockId);
    std::string const key  = "block:" + norm;
    TexEntry&         e    = entryFor(key);
    if (e.tried) return e.srv;
    if (sBudget <= 0) return nullptr;
    --sBudget;
    e.tried = true;
    // 3D 模型方块（铁砧 / 砂轮 / 附魔台 / 箱子 等）优先使用内置渲染图，避免立方体合成失真
    if (loadRenderImage(renderImageStem(norm), e)) return e.srv;
    try {
        auto ref = Block::tryGetFromRegistry(HashedString(norm));
        if (!ref) {
            logMissingOnce(key);
            return nullptr;
        }
        std::vector<unsigned char> rgba;
        int w = 0, h = 0;
        if (!buildBlockIcon(ref.value(), rgba, w, h)) {
            logMissingOnce(key);
            return nullptr;
        }
        if (!uploadTexture(w, h, rgba, e)) {
            e.srv = nullptr;
            return nullptr;
        }
        return e.srv;
    } catch (...) {
        e.srv = nullptr;
        return nullptr;
    }
}

ID3D11ShaderResourceView* itemIconSrv(std::string const& itemId) {
    std::string const norm  = normalizeId(itemId);
    std::string const shortName = shortId(norm);
    std::string const key   = "item:" + norm;
    TexEntry&         e     = entryFor(key);
    if (e.tried) return e.srv;
    if (sBudget <= 0) return nullptr;
    --sBudget;
    e.tried = true;

    // 1) 物品贴图（item_texture.json / 常见路径）
    std::vector<std::string> candidates;
    ensureItemTextureMap();
    {
        auto it = sItemTexPath.find(lowerCopy(shortName));
        if (it != sItemTexPath.end()) candidates.push_back(it->second);
    }
    if (shortName.size() > 10 && shortName.ends_with("_spawn_egg")) {
        std::string const entity = shortName.substr(0, shortName.size() - 10);
        auto it = sItemTexPath.find("spawn_egg_" + lowerCopy(entity));
        if (it != sItemTexPath.end()) candidates.push_back(it->second);
        candidates.push_back("textures/items/spawn_eggs/spawn_egg_" + entity);
        candidates.push_back("textures/items/spawn_egg_" + entity);
    }
    candidates.push_back(itemTextureCandidate(shortName));
    std::string const snake = snakeCase(shortName);
    if (char const* aliasTex = findItemIconAlias(shortName)) {
        candidates.push_back(std::string("textures/items/") + aliasTex);
    }
    if (snake != shortName) {
        candidates.push_back(itemTextureCandidate(snake));
        candidates.push_back("textures/items/" + snake);
    }
    for (auto const& path : candidates) {
        if (path.empty()) continue;
        if (loadTextureFromPack(path, e)) return e.srv;
    }
    // 1b) 内置渲染图：3D 模型方块（铁砧 / 砂轮 / 附魔台 / 铜傀儡像 等）与缺失贴图物品（旗帜 / 盾牌 / 调试棒 / 长矛 / 鹦鹉螺盔甲）
    //     优先于等轴测合成；若资源包已有官方物品贴图，上面 1) 已优先命中。
    if (loadRenderImage(renderImageStem(norm), e)) return e.srv;
    // 2) 方块物品：方块等距预览（若该 ID 是已注册方块）
    try {
        auto ref = Block::tryGetFromRegistry(HashedString(norm));
        if (ref) {
            std::vector<unsigned char> rgba;
            int w = 0, h = 0;
            if (buildBlockIcon(ref.value(), rgba, w, h) && uploadTexture(w, h, rgba, e)) return e.srv;
        }
    } catch (...) {
    }
    // 2a-bis) 方块物品等距合成失败时：用 BlockGraphics 声明路径（含目录变体）取一张平面贴图兜底
    // （如 anvil 的贴图位于 blocks/ 或 blocks/redstone/ 下，BlockGraphics 路径与实际包路径可能不一致）
    try {
        auto ref = Block::tryGetFromRegistry(HashedString(norm));
        if (ref) {
            if (auto const* g = BlockGraphics::getForBlock(ref.value())) {
                for (uint64_t face : {static_cast<uint64_t>(FacingID::Up), static_cast<uint64_t>(FacingID::North), static_cast<uint64_t>(FacingID::East)}) {
                    try {
                        auto const& uv = g->getTexture(face, ref.value().getBlockType().getVariant(ref.value()));
                        std::string const declared = uv.sourceFileLocation->mPath->value;
                        if (declared.empty()) continue;
                        auto const slash = declared.find_last_of('/');
                        std::string const base = (slash == std::string::npos) ? declared : declared.substr(slash + 1);
                        std::string const cands[] = {
                            declared,
                            "textures/blocks/" + base,
                            "textures/blocks/redstone/" + base,
                        };
                        for (auto const& cpath : cands) {
                            if (loadTextureFromPack(cpath, e)) return e.srv;
                        }
                    } catch (...) {
                    }
                }
            }
        }
    } catch (...) {
    }
    // 2b) 最后尝试扁平方块贴图（未注册为方块但仍有贴图的物品；anvil 等方块物品的常见命名）
    if (shortName != "air") {
        static std::unordered_map<std::string, std::string> const kBlockFlatAlias{
            {"anvil", "anvil_base"},
            {"chipped_anvil", "anvil_base"},
            {"damaged_anvil", "anvil_base"},
        };
        std::string const flatBase = shortName;
        auto fa = kBlockFlatAlias.find(flatBase);
        std::string const flatName = fa != kBlockFlatAlias.end() ? fa->second : flatBase;
        for (std::string const& bn : {flatName, flatName + "_top", flatName + "_top_damaged_0", flatName + "_base", flatName + "_side"}) {
            if (loadTextureFromPack("textures/blocks/" + bn, e)) return e.srv;
            if (loadTextureFromPack("textures/blocks/redstone/" + bn, e)) return e.srv;
        }
        if (snake != shortName && loadTextureFromPack("textures/blocks/" + snake, e)) return e.srv;
    }
    // 3) 刷怪蛋物品：回退实体外观图（避免递归：直接读实体图）
    if (shortName.size() > 10 && shortName.ends_with("_spawn_egg")) {
        std::string const entity    = shortName.substr(0, shortName.size() - 10);
        std::string const entityNorm = "minecraft:" + entity;
        if (loadHeadImage(entityHeadImageStem(entityNorm, false), e)) return e.srv;
        std::string const stem      = entityImageStem(entityNorm, false);
        if (!stem.empty()) {
            std::string bytes;
            if (readDiskFile(modDir() / "assets" / "entities" / (stem + ".png"), bytes)) {
                std::vector<unsigned char> rgba;
                int w = 0, h = 0;
                if (decodeImage(bytes, rgba, w, h) && uploadTexture(w, h, rgba, e)) return e.srv;
            }
        }
    }
    logMissingOnce(key);
    e.srv = nullptr;
    return nullptr;
}

ID3D11ShaderResourceView* entityIconSrv(std::string const& typeName, bool isPlayer) {
    std::string const norm = normalizeId(typeName.empty() ? (isPlayer ? "minecraft:player" : "") : typeName);
    std::string const key  = std::string("entity:") + norm + (isPlayer ? ":player" : "");
    TexEntry&         e    = entryFor(key);
    if (e.tried) return e.srv;
    if (sBudget <= 0) return nullptr;
    --sBudget;
    e.tried = true;
    // 优先使用实体头像（Wiki Face 图；列表 / 详情 / 刷怪蛋更直观），未配头像时回退全身外观图
    if (loadHeadImage(entityHeadImageStem(norm, isPlayer), e)) return e.srv;
    std::string const stem = entityImageStem(norm, isPlayer);
    if (!stem.empty()) {
        std::string bytes;
        if (readDiskFile(modDir() / "assets" / "entities" / (stem + ".png"), bytes)) {
            std::vector<unsigned char> rgba;
            int w = 0, h = 0;
            if (decodeImage(bytes, rgba, w, h) && uploadTexture(w, h, rgba, e)) return e.srv;
        }
    }
    // 回退：刷怪蛋图标
    ensureItemTextureMap();
    std::string const shortName = shortId(norm);
    if (!isPlayer && !shortName.empty() && shortName != "player") {
        std::string const eggId = "minecraft:" + shortName + "_spawn_egg";
        // 直接尝试物品图标路径（不走 itemIconSrv 的缓存/budget 递归）
        std::string eggKey = "item:" + eggId;
        if (auto it = sTexCache.find(eggKey); it != sTexCache.end() && it->second.srv) {
            e.srv = it->second.srv;
            e.w   = it->second.w;
            e.h   = it->second.h;
            return e.srv;
        }
        std::vector<std::string> cands;
        auto mapIt = sItemTexPath.find(lowerCopy(shortName + "_spawn_egg"));
        if (mapIt != sItemTexPath.end()) cands.push_back(mapIt->second);
        cands.push_back("textures/items/spawn_eggs/spawn_egg_" + shortName);
        for (auto const& path : cands) {
            if (loadTextureFromPack(path, e)) return e.srv;
        }
    }
    logMissingOnce(key + " stem=" + stem);
    e.srv = nullptr;
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// 表 / 名称
// ---------------------------------------------------------------------------
std::vector<IdEntry> const& itemIds() {
    static std::vector<IdEntry> const table = buildTable(kItemIdTable, kItemIdCount);
    return table;
}
std::vector<IdEntry> const& blockIds() {
    static std::vector<IdEntry> const table = buildTable(kBlockIdTable, kBlockIdCount);
    return table;
}
std::vector<IdEntry> const& entityIds() {
    static std::vector<IdEntry> const table = buildTable(kEntityIdTable, kEntityIdCount);
    return table;
}

std::string normalizeId(std::string const& raw) {
    std::string s = trimCopy(raw);
    if (s.empty()) return s;
    if (s.find(':') == std::string::npos) s = "minecraft:" + s;
    std::string const lower = lowerCopy(s);
    // 大小写不敏感匹配内置表，返回真实 ID（保留 appleEnchanted / seaLantern 等 camelCase 规范写法）
    // O(1) 查找：提前构建小写 → 规范 ID 映射（原先每次线性扫 1739 条并逐条分配小写字符串，
    // 实体页每帧每行调用 normalizeId/entityZh，导致明显掉帧）。
    auto const& map = lowerIdMap();
    auto        it  = map.find(lower);
    return it != map.end() ? it->second : lower;
}
std::string shortId(std::string const& id) {
    auto pos = id.find(':');
    return pos == std::string::npos ? id : id.substr(pos + 1);
}

std::string zhName(std::string const& id, char const* kind) {
    std::string const norm = normalizeId(id);
    if (kind) {
        std::string k(kind);
        if (k == "item") {
            if (auto z = findZh(itemIds(), norm); !z.empty()) return z;
        } else if (k == "block") {
            if (auto z = findZh(blockIds(), norm); !z.empty()) return z;
        } else if (k == "entity") {
            if (auto z = findZh(entityIds(), norm); !z.empty()) return z;
        }
    }
    // 回退：游戏当前语言的本地化键
    std::string const shortName = shortId(norm);
    char const*       key       = nullptr;
    if (kind && std::string(kind) == "item") key = "item.";
    else if (kind && std::string(kind) == "block") key = "tile.";
    else if (kind && std::string(kind) == "entity") key = "entity.";
    if (key) {
        std::string r = runtimeLocaleName(std::string(key) + shortName + ".name");
        if (!r.empty()) return r;
    }
    return norm.empty() ? "" : norm;
}
std::string itemZh(std::string const& id) { return zhName(id, "item"); }
std::string blockZh(std::string const& id) { return zhName(id, "block"); }
std::string entityZh(std::string const& id) { return zhName(id, "entity"); }

// ---------------------------------------------------------------------------
// 图标
// ---------------------------------------------------------------------------
ImTextureID itemIcon(std::string const& itemId) { return reinterpret_cast<ImTextureID>(itemIconSrv(itemId)); }
ImTextureID blockIcon(std::string const& blockId) { return reinterpret_cast<ImTextureID>(blockIconSrv(blockId)); }
ImTextureID blockIcon(Block const& block) { return blockIcon(block.getTypeName()); }
ImTextureID entityIcon(std::string const& typeName, bool isPlayer) {
    return reinterpret_cast<ImTextureID>(entityIconSrv(typeName, isPlayer));
}

ImVec2 iconNaturalSize(ImTextureID tex, float fallback) {
    if (!tex) return ImVec2(fallback, fallback);
    auto* srv = reinterpret_cast<ID3D11ShaderResourceView*>(tex);
    auto  it  = sSrvSize.find(srv);
    if (it != sSrvSize.end()) return it->second;
    return ImVec2(fallback, fallback);
}

void drawIcon(ImDrawList* dl, ImTextureID tex, ImVec2 pMin, ImVec2 pMax, float rounding, ImU32 bg, bool fit) {
    if (!dl) return;
    ImVec2 const size(pMax.x - pMin.x, pMax.y - pMin.y);
    if (size.x <= 0.0f || size.y <= 0.0f) return;
    if (bg) dl->AddRectFilled(pMin, pMax, bg, rounding);
    if (tex) {
        ImVec2 rmin = pMin, rmax = pMax;
        if (fit && size.x > 0.0f && size.y > 0.0f) {
            ImVec2 const nat = iconNaturalSize(tex, 0.0f);
            if (nat.x > 0.0f && nat.y > 0.0f) {
                float const sc = std::min(size.x / nat.x, size.y / nat.y);
                float const w  = nat.x * sc, h = nat.y * sc;
                rmin = ImVec2(pMin.x + (size.x - w) * 0.5f, pMin.y + (size.y - h) * 0.5f);
                rmax = ImVec2(rmin.x + w, rmin.y + h);
            }
        }
        dl->AddImage(tex, rmin, rmax, ImVec2(0, 0), ImVec2(1, 1));
    }
    // 无图标（空槽位 / 未知物品）：什么都不画（旧版画 "?" 占位，用户反馈空槽位显示问号不如留空）
}

void iconWidget(ImTextureID tex, float size) {
    ImVec2 const p = ImGui::GetCursorScreenPos();
    drawIcon(ImGui::GetWindowDrawList(), tex, p, ImVec2(p.x + size, p.y + size), 4.0f, IM_COL32(18, 20, 26, 150), true);
    ImGui::Dummy(ImVec2(size, size));
}

// ---------------------------------------------------------------------------
// 生命周期 / 诊断
// ---------------------------------------------------------------------------
void setModDir(std::filesystem::path const& dir) {
    std::error_code ec;
    auto            abs = std::filesystem::absolute(dir, ec);
    sModDir             = ec ? dir : abs;
}
std::filesystem::path const& modDir() { return sModDir; }

void frameReset() { sBudget = kDecodesPerFrame; }

void releaseAll() {
    for (auto& [k, e] : sTexCache) {
        if (e.srv) e.srv->Release();
        e.srv = nullptr;
    }
    sTexCache.clear();
    sSrvSize.clear();
    sMissingLogged.clear();
}

void clearCaches() {
    releaseAll();
    sItemTexMapTried = false;
    sItemTexMapOk    = false;
    sItemTexPath.clear();
}

bool hasProbed() { return sProbed; }

void probe() {
    if (sProbed) return;
    auto* client = world().client;
    if (!client || !world().inWorld) return;
    sProbed = true;
    diag::log(
        "Assets probe: modDir=%s itemTable=%zu blockTable=%zu entityTable=%zu entityImages=%zu entityHeads=%zu",
        modDir().string().c_str(),
        itemIds().size(),
        blockIds().size(),
        entityIds().size(),
        static_cast<size_t>(kEntityImageCount),
        static_cast<size_t>(kEntityHeadImageCount)
    );
    try {
        std::string bytes;
        bool okJson = loadPackBytes("textures/item_texture", {".json"}, bytes);
        diag::log("Assets probe: packs.load(textures/item_texture.json) ok=%d size=%zu", okJson ? 1 : 0, bytes.size());
        if (okJson) {
            ensureItemTextureMap();
            diag::log("Assets probe: item_texture map ok=%d keys=%zu", sItemTexMapOk ? 1 : 0, sItemTexPath.size());
        }
        bytes.clear();
        bool okLang = loadPackBytes("texts/zh_CN", {".lang"}, bytes);
        diag::log("Assets probe: packs.load(texts/zh_CN.lang) ok=%d size=%zu", okLang ? 1 : 0, bytes.size());
        try {
            auto locale = getI18n().getCurrentLanguage();
            std::string const& code = *locale->mCode;
            auto const&        strs = locale->mStrings.get();
            diag::log("Assets probe: locale=%s strings=%zu", code.c_str(), strs.size());
            for (char const* k : {"entity.zombie.name", "entity.player.name", "item.apple.name", "tile.chest.name", "tile.nether_brick.name"}) {
                std::string out;
                bool        got = locale->get(k, out, {});
                diag::log("Assets probe: locale[%s] got=%d -> %s", k, got ? 1 : 0, out.c_str());
            }
        } catch (std::exception const& ex) {
            diag::log("Assets probe: locale exception: %s", ex.what());
        }
        // 方块注册表 + 贴图路径
        for (char const* id : {"minecraft:chest", "minecraft:nether_brick", "minecraft:stone", "minecraft:anvil", "minecraft:oak_planks"}) {
            auto ref = Block::tryGetFromRegistry(HashedString(id));
            if (ref) {
                auto const* g = BlockGraphics::getForBlock(ref.value());
                std::string topPath, sidePath;
                if (g) {
                    try {
                        auto const& uvUp = g->getTexture(static_cast<uint64_t>(FacingID::Up), ref.value().getBlockType().getVariant(ref.value()));
                        topPath = uvUp.sourceFileLocation->mPath->value;
                        auto const& uvN = g->getTexture(static_cast<uint64_t>(FacingID::North), ref.value().getBlockType().getVariant(ref.value()));
                        sidePath = uvN.sourceFileLocation->mPath->value;
                    } catch (...) {
                    }
                }
                diag::log("Assets probe: block %s ok=1 top=%s side=%s", id, topPath.c_str(), sidePath.c_str());
            } else {
                diag::log("Assets probe: block %s ok=0", id);
            }
        }
        // 触发几项图标加载（结果由后续日志体现）
        frameReset();
        sBudget = 160;
        ImTextureID apple = itemIcon("minecraft:apple");
        ImTextureID stone = itemIcon("minecraft:stone");
        ImTextureID chest = blockIcon("minecraft:chest");
        ImTextureID sword = itemIcon("minecraft:diamond_sword");
        ImTextureID ingot = itemIcon("minecraft:gold_ingot");
        ImTextureID egg   = itemIcon("minecraft:zombie_spawn_egg");
        ImTextureID red   = itemIcon("minecraft:redstone");
        ImTextureID zombie = entityIcon("minecraft:zombie");
        ImTextureID player = entityIcon("minecraft:player", true);
        diag::log("Assets probe: icons apple=%d stone=%d chest=%d sword=%d ingot=%d egg=%d redstone=%d zombie=%d player=%d",
            apple ? 1 : 0, stone ? 1 : 0, chest ? 1 : 0, sword ? 1 : 0, ingot ? 1 : 0, egg ? 1 : 0, red ? 1 : 0, zombie ? 1 : 0, player ? 1 : 0);
        {
            char const* aliasIds[] = {
                "minecraft:bow", "minecraft:crossbow", "minecraft:appleEnchanted", "minecraft:golden_apple",
                "minecraft:empty_map", "minecraft:lapis_lazuli", "minecraft:porkchop", "minecraft:enchanted_book",
                "minecraft:acacia_boat", "minecraft:acacia_sign", "minecraft:iron_door", "minecraft:wooden_sword",
                "minecraft:milk_bucket", "minecraft:turtle_helmet", "minecraft:baked_potato", "minecraft:frame",
            };
            std::string line;
            for (char const* id : aliasIds) {
                ImTextureID t = itemIcon(id);
                line += std::string(id + 10) + "=" + (t ? "1" : "0") + " ";
            }
            diag::log("Assets probe: icons-aliases %s", line.c_str());
        }
        {
            char const* extra[] = {
                "minecraft:anvil", "minecraft:mutton", "minecraft:cooked_mutton", "minecraft:salmon",
                "minecraft:oak_planks", "minecraft:enchanting_table", "minecraft:crafting_table", "minecraft:furnace",
            };
            std::string line;
            for (char const* id : extra) {
                ImTextureID t = itemIcon(id);
                line += std::string(id + 10) + "=" + (t ? "1" : "0") + " ";
            }
            diag::log("Assets probe: icons-extra %s", line.c_str());
        }
    } catch (std::exception const& ex) {
        diag::log("Assets probe: exception: %s", ex.what());
    } catch (...) {
        diag::log("Assets probe: unknown exception");
    }
}

} // namespace bedieditor::assets
