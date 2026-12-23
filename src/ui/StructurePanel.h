#pragma once

namespace bedieditor {

// 「结构」页签：选区导出 / 导入 .mcstructure
class StructurePanel {
public:
    static StructurePanel& getInstance();
    void draw();

private:
    StructurePanel() = default;
};

} // namespace bedieditor
