#pragma once

namespace bedieditor {

// 「区块」页签：区块复制/粘贴（剪贴板 + 文件）与 HSA 编辑
class ChunkPanel {
public:
    static ChunkPanel& getInstance();
    void draw();

private:
    ChunkPanel() = default;
};

} // namespace bedieditor
