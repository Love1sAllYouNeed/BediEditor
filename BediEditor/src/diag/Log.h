#pragma once

#include <string>

namespace bedieditor::diag {

// 初始化自诊断日志（写入 mods/BediEditor/logs/bedieditor.log）
void init(std::string const& path);

void log(const char* fmt, ...);

} // namespace bedieditor::diag
