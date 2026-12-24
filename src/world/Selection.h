#pragma once

#include <algorithm>
#include <vector>

namespace bedieditor {

// 矩形（世界方块坐标，含端点）
struct SelRect {
    int x1 = 0, z1 = 0, x2 = 0, z2 = 0;
};

// 选区操作：add=true 并入，false 减去（按顺序生效，后减的挖掉先加的）
struct SelOp {
    SelRect r;
    bool    add = true;
};

inline SelRect normalizeSelRect(int x1, int z1, int x2, int z2) {
    SelRect r;
    r.x1 = std::min(x1, x2);
    r.x2 = std::max(x1, x2);
    r.z1 = std::min(z1, z2);
    r.z2 = std::max(z1, z2);
    return r;
}

inline bool pointInSelRect(SelRect const& r, int x, int z) {
    return x >= r.x1 && x <= r.x2 && z >= r.z1 && z <= r.z2;
}

// 按操作顺序判断某列是否在选区内
inline bool pointInSelOps(std::vector<SelOp> const& ops, int x, int z) {
    bool in = false;
    for (auto const& op : ops) {
        if (pointInSelRect(op.r, x, z)) in = op.add;
    }
    return in;
}

// 选区外包框（所有加选操作）与有效状态
inline bool selOpsBBox(std::vector<SelOp> const& ops, SelRect& out) {
    bool any = false;
    for (auto const& op : ops) {
        if (!op.add) continue;
        if (!any) {
            out = op.r;
            any = true;
        } else {
            out.x1 = std::min(out.x1, op.r.x1);
            out.z1 = std::min(out.z1, op.r.z1);
            out.x2 = std::max(out.x2, op.r.x2);
            out.z2 = std::max(out.z2, op.r.z2);
        }
    }
    return any;
}

// 选区边界线段（世界方块坐标）：水平边 z1==z2，垂直边 x1==x2；方向恒为 x1<=x2 / z1<=z2
struct SelEdge {
    int x1 = 0, z1 = 0, x2 = 0, z2 = 0;
};

// 由一串矩形加/减操作精确合成的选区（PS 风格：任意直角多边形区域，可带洞）
// 用坐标压缩在 O(n^2) 网格上求值：n = 操作数（通常个位数），与选区覆盖面积无关，
// 所以大选区也能精确得到填充矩形、边界线段、实际格数与紧包围框。
struct SelRegion {
    bool                 valid = false;
    SelRect              bbox{};     // 实际选中区域的紧包围框（不是加选矩形的外包框）
    long long            count = 0;  // 实际选中格数
    std::vector<SelRect> fills;      // 互不重叠的填充矩形（按行合并），覆盖精确区域
    std::vector<SelEdge> edges;      // 合并后的边界线段：外轮廓与洞都包含，用于画流动虚线
};

inline SelRegion buildSelRegion(std::vector<SelOp> const& ops) {
    SelRegion out;
    if (ops.empty()) return out;

    // 坐标压缩：所有操作边界（x1 与 x2+1、z1 与 z2+1）把平面切成若干矩形单元，
    // 每个单元内所有列的归属一致。
    std::vector<int> xs, zs;
    xs.reserve(ops.size() * 2);
    zs.reserve(ops.size() * 2);
    for (auto const& op : ops) {
        xs.push_back(op.r.x1);
        xs.push_back(op.r.x2 + 1);
        zs.push_back(op.r.z1);
        zs.push_back(op.r.z2 + 1);
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(zs.begin(), zs.end());
    zs.erase(std::unique(zs.begin(), zs.end()), zs.end());
    int const nx = static_cast<int>(xs.size()) - 1;
    int const nz = static_cast<int>(zs.size()) - 1;
    if (nx <= 0 || nz <= 0) return out;

    std::vector<unsigned char> in(static_cast<size_t>(nx) * static_cast<size_t>(nz), 0);
    auto cell = [&](int i, int j) -> bool {
        return in[static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i)] != 0;
    };
    for (int j = 0; j < nz; ++j) {
        for (int i = 0; i < nx; ++i) {
            in[static_cast<size_t>(j) * static_cast<size_t>(nx) + static_cast<size_t>(i)] =
                pointInSelOps(ops, xs[i], zs[j]) ? 1 : 0;
        }
    }

    // 填充矩形：按行把连续选中的单元合并成水平条带
    bool any = false;
    int  minX = 0, minZ = 0, maxX = 0, maxZ = 0;
    for (int j = 0; j < nz; ++j) {
        int i = 0;
        while (i < nx) {
            if (!cell(i, j)) {
                ++i;
                continue;
            }
            int const i0 = i;
            while (i < nx && cell(i, j)) ++i;
            SelRect r;
            r.x1 = xs[i0];
            r.x2 = xs[i] - 1;
            r.z1 = zs[j];
            r.z2 = zs[j + 1] - 1;
            out.fills.push_back(r);
            out.count += static_cast<long long>(r.x2 - r.x1 + 1) * static_cast<long long>(r.z2 - r.z1 + 1);
            if (!any) {
                minX = r.x1;
                maxX = r.x2;
                minZ = r.z1;
                maxZ = r.z2;
                any  = true;
            } else {
                minX = std::min(minX, r.x1);
                maxX = std::max(maxX, r.x2);
                minZ = std::min(minZ, r.z1);
                maxZ = std::max(maxZ, r.z2);
            }
        }
    }
    if (!any) return out;
    out.valid = true;
    out.bbox  = SelRect{minX, minZ, maxX, maxZ};

    // 边界线段：选中单元与未选中（或界外）单元之间的边；同一直线上的连续段合并成一条
    // 上、下边界（水平）
    for (int j = 0; j < nz; ++j) {
        {
            int i = 0;
            while (i < nx) {
                bool const b = cell(i, j) && (j == 0 || !cell(i, j - 1));
                if (!b) {
                    ++i;
                    continue;
                }
                int const i0 = i;
                while (i < nx && cell(i, j) && (j == 0 || !cell(i, j - 1))) ++i;
                out.edges.push_back(SelEdge{xs[i0], zs[j], xs[i], zs[j]});
            }
        }
        {
            int i = 0;
            while (i < nx) {
                bool const b = cell(i, j) && (j == nz - 1 || !cell(i, j + 1));
                if (!b) {
                    ++i;
                    continue;
                }
                int const i0 = i;
                while (i < nx && cell(i, j) && (j == nz - 1 || !cell(i, j + 1))) ++i;
                out.edges.push_back(SelEdge{xs[i0], zs[j + 1], xs[i], zs[j + 1]});
            }
        }
    }
    // 左、右边界（垂直）
    for (int i = 0; i < nx; ++i) {
        {
            int j = 0;
            while (j < nz) {
                bool const b = cell(i, j) && (i == 0 || !cell(i - 1, j));
                if (!b) {
                    ++j;
                    continue;
                }
                int const j0 = j;
                while (j < nz && cell(i, j) && (i == 0 || !cell(i - 1, j))) ++j;
                out.edges.push_back(SelEdge{xs[i], zs[j0], xs[i], zs[j]});
            }
        }
        {
            int j = 0;
            while (j < nz) {
                bool const b = cell(i, j) && (i == nx - 1 || !cell(i + 1, j));
                if (!b) {
                    ++j;
                    continue;
                }
                int const j0 = j;
                while (j < nz && cell(i, j) && (i == nx - 1 || !cell(i + 1, j))) ++j;
                out.edges.push_back(SelEdge{xs[i + 1], zs[j0], xs[i + 1], zs[j]});
            }
        }
    }
    return out;
}

} // namespace bedieditor
