#pragma once

namespace bedieditor {

// 「群系」页签：读当前群系 / 选择目标群系 / 把选区覆盖的列（整列所有 Y）改为目标群系
class BiomePanel {
public:
    static BiomePanel& getInstance();
    void draw();
};

} // namespace bedieditor
