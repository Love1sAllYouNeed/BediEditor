#include "diag/Log.h"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>

namespace bedieditor::diag {

namespace {
FILE*       s_file = nullptr;
std::mutex  s_mutex;
bool        s_inited = false;
} // namespace

void init(std::string const& path) {
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_inited) return;
    try {
        std::filesystem::path p(path);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
        s_file = fopen(path.c_str(), "a");
    } catch (...) {
        s_file = nullptr;
    }
    s_inited = true;
}

void log(const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!s_file) return;

    char timebuf[32] = {};
    std::time_t t = std::time(nullptr);
    std::tm     tm{};
    localtime_s(&tm, &t);
    std::strftime(timebuf, sizeof(timebuf), "%H:%M:%S", &tm);

    fprintf(s_file, "[%s] ", timebuf);
    va_list args;
    va_start(args, fmt);
    vfprintf(s_file, fmt, args);
    va_end(args);
    fprintf(s_file, "\n");
    fflush(s_file);
}

} // namespace bedieditor::diag
