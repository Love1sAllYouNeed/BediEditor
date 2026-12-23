#pragma once

#include "ui/UiTheme.h"

#include <imgui.h>

#include <cstdarg>
#include <cstdio>

namespace bedieditor::hints {

// 页面描述模式：true=保留控件旁文字描述；false=精简模式（描述移入悬停提示）
inline bool inlineDesc() { return !UiTheme::getInstance().compactHints(); }

// 自定义悬停提示：背景不透明度取设置里的「提示框背景不透明度」（只影响提示框，不影响菜单/弹窗）
inline void tooltip(char const* text) {
    if (!text || !*text) return;
    UiTheme& th = UiTheme::getInstance();
    ImVec4   bg = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
    bg.w        = th.settings().tooltipOpacity;
    ImGui::PushStyleColor(ImGuiCol_PopupBg, bg);
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
    ImGui::PopStyleColor();
}

template <typename... Args>
inline void tooltipf(char const* fmt, Args... args) {
    char buf[1024];
    std::snprintf(buf, sizeof(buf), fmt, args...);
    tooltip(buf);
}

// 精简模式：如果“上一个控件”被悬停，显示其说明文字；保留模式不显示（说明已在页面内）
inline void tipLast(char const* text) {
    if (inlineDesc()) return;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text);
}

// 内联“?”说明图标（精简模式下用于分区 / 工具栏的汇总说明）
inline void hintIcon(char const* text, char const* id = "##hint") {
    if (!text || !*text) return;
    ImGui::PushID(id);
    ImGui::TextDisabled("(?)");
    bool const hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    if (hovered) tooltip(text);
}

// 分区标题：保留模式只画分隔标题（说明由调用方内联绘制）；精简模式在标题旁加 “?” 提示
inline void section(char const* title, char const* desc = nullptr) {
    ImGui::SeparatorText(title);
    if (desc && *desc && UiTheme::getInstance().compactHints()) {
        ImGui::SameLine(0.0f, 6.0f);
        hintIcon(desc);
    }
}

// 说明文字（保留模式内联显示；精简模式不显示，由 tipLast/hintIcon 承担提示）
inline void descLine(char const* text) {
    if (inlineDesc() && text && *text) ImGui::TextDisabled("%s", text);
}

template <typename... Args>
inline void descLinef(char const* fmt, Args... args) {
    if (!inlineDesc()) return;
    ImGui::TextDisabled(fmt, args...);
}

} // namespace bedieditor::hints
