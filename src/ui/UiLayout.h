#pragma once

#include <imgui.h>

#include <cstdarg>
#include <cstdio>

// 自适应换行布局：窄窗口时，SameLine 之后的按钮/控件若放不下会自动换到下一行，
// 避免被右侧边框遮住而看不见/无法点击。用法：包含本头文件，把要自动换行的
// ImGui::Button / SmallButton / Checkbox / Combo / SliderInt / InputText / TextDisabled
// 等换成 bedieditor::ui:: 同名封装即可（前面的 ImGui::SameLine() 保持不变）。
namespace bedieditor::ui {

// 去掉 "##id" 后缀后的可见文本宽度
inline float visibleTextWidth(char const* label) {
    if (!label || !*label) return 0.0f;
    char const* end = label;
    while (end[0] && !(end[0] == '#' && end[1] == '#')) ++end;
    return ImGui::CalcTextSize(label, end).x;
}

inline float lineRightEdge() {
    ImVec2 const cur = ImGui::GetCursorScreenPos();
    return cur.x + ImGui::GetContentRegionAvail().x;
}

// 当前光标是否与上一项在同一行（SameLine 之后）
inline bool onSameLineAsPrev() {
    ImVec2 const cur = ImGui::GetCursorScreenPos();
    ImVec2 const mx  = ImGui::GetItemRectMax();
    return cur.y < mx.y - 1.0f;
}

// 若加宽 w 的下一项会超出右侧，则换行。
inline bool wrapIfNeeded(float w) {
    if (!onSameLineAsPrev()) return false;
    ImVec2 const cur = ImGui::GetCursorScreenPos();
    if (cur.x + w > lineRightEdge() + 0.5f) {
        ImGui::NewLine();
        return true;
    }
    return false;
}

inline float buttonWidthOf(char const* label, ImVec2 size = ImVec2(0.0f, 0.0f)) {
    if (size.x > 0.0f) return size.x;
    ImGuiStyle const& st = ImGui::GetStyle();
    return visibleTextWidth(label) + st.FramePadding.x * 2.0f;
}

inline bool Button(char const* label, ImVec2 size = ImVec2(0.0f, 0.0f)) {
    wrapIfNeeded(buttonWidthOf(label, size));
    return ImGui::Button(label, size);
}

inline bool SmallButton(char const* label) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.FramePadding.x * 2.0f);
    return ImGui::SmallButton(label);
}

inline float checkboxWidthOf(char const* label) {
    ImGuiStyle const& st = ImGui::GetStyle();
    return ImGui::GetFrameHeight() + st.ItemInnerSpacing.x + visibleTextWidth(label);
}

inline bool Checkbox(char const* label, bool* v) {
    wrapIfNeeded(checkboxWidthOf(label));
    return ImGui::Checkbox(label, v);
}

// 注意：控件的实际宽度须由调用方 SetNextItemWidth 或在控件前用 CalcItemWidth 约定；
// 这里在布局前估算（默认取 ImGui 的 CalcItemWidth()）。
inline bool Combo(char const* label, int* current, char const* const items[], int count) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::Combo(label, current, items, count);
}

inline bool SliderInt(char const* label, int* v, int vmin, int vmax, char const* fmt = nullptr) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::SliderInt(label, v, vmin, vmax, fmt);
}

inline bool SliderFloat(char const* label, float* v, float vmin, float vmax, char const* fmt = nullptr) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::SliderFloat(label, v, vmin, vmax, fmt);
}

inline bool InputText(char const* label, char* buf, size_t bufSize, ImGuiInputTextFlags flags = 0) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::InputText(label, buf, bufSize, flags);
}

inline bool InputTextWithHint(
    char const*          label,
    char const*          hint,
    char*                buf,
    size_t               bufSize,
    ImGuiInputTextFlags  flags = 0
) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::InputTextWithHint(label, hint, buf, bufSize, flags);
}

inline bool InputInt(char const* label, int* v, int step = 0, int stepFast = 0, ImGuiInputTextFlags flags = 0) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::InputInt(label, v, step, stepFast, flags);
}

inline bool InputFloat(char const* label, float* v, float step = 0.0f, float stepFast = 0.0f, char const* fmt = "%.3f", ImGuiInputTextFlags flags = 0) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::InputFloat(label, v, step, stepFast, fmt, flags);
}

inline bool InputDouble(char const* label, double* v, double step = 0.0, double stepFast = 0.0, char const* fmt = "%.3f", ImGuiInputTextFlags flags = 0) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::InputDouble(label, v, step, stepFast, fmt, flags);
}

inline bool InputScalar(char const* label, ImGuiDataType dataType, void* data, void const* step = nullptr, void const* stepFast = nullptr, char const* fmt = nullptr, ImGuiInputTextFlags flags = 0) {
    ImGuiStyle const& st = ImGui::GetStyle();
    wrapIfNeeded(visibleTextWidth(label) + st.ItemInnerSpacing.x + ImGui::CalcItemWidth());
    return ImGui::InputScalar(label, dataType, data, step, stepFast, fmt, flags);
}

inline bool ColorButton(char const* descId, ImVec4 const& col, ImGuiColorEditFlags flags = 0, ImVec2 const& size = ImVec2(0.0f, 0.0f)) {
    wrapIfNeeded((size.x > 0.0f ? size.x : ImGui::GetFrameHeight()) + 2.0f);
    return ImGui::ColorButton(descId, col, flags, size);
}

// 多行/超宽文本：先按 SameLine 位置自动换行；随后若仍超宽则启用自动折行。
inline void TextWrappedAuto(char const* text) {
    if (!text || !*text) return;
    float const w = ImGui::CalcTextSize(text).x;
    wrapIfNeeded(w);
    if (w > ImGui::GetContentRegionAvail().x + 0.5f) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
    } else {
        ImGui::TextUnformatted(text);
    }
}

inline void Text(char const* fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    TextWrappedAuto(buf);
}

inline void TextColored(ImVec4 const& col, char const* fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    float const w = ImGui::CalcTextSize(buf).x;
    wrapIfNeeded(w);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    if (w > ImGui::GetContentRegionAvail().x + 0.5f) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(buf);
        ImGui::PopTextWrapPos();
    } else {
        ImGui::TextUnformatted(buf);
    }
    ImGui::PopStyleColor();
}

inline void TextDisabled(char const* fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    float const w = ImGui::CalcTextSize(buf).x;
    wrapIfNeeded(w);
    if (w > ImGui::GetContentRegionAvail().x + 0.5f) {
        ImVec4 const dis = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        ImGui::PushStyleColor(ImGuiCol_Text, dis);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(buf);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    } else {
        ImGui::TextDisabled("%s", buf);
    }
}

} // namespace bedieditor::ui
