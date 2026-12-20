#pragma once

namespace bedieditor {

// 方块检查器：显示选中方块的名称、坐标、生物群系与方块实体 NBT（只读）
class BlockInspector {
public:
    static BlockInspector& getInstance();
    void draw();
};

} // namespace bedieditor
