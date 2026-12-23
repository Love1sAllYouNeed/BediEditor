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

} // namespace bedieditor
