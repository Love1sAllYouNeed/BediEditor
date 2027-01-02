#pragma once

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace bedieditor {

// SNBT 多行文本框：按窗口宽度自动换行。
// ImGui 1.91.9 的 InputTextMultiline 不支持自动换行（只能横向滚动）；这里维护两份文本：
//  - mRaw：真实 SNBT（写入 NBT / 传给解析器）；
//  - mDisp：显示缓冲，在安全位置（空白 / `,` `{` `[` `}` `]` 之后，不拆 token、不拆字符串）插入换行。
// 失焦时把显示缓冲还原为原始文本（字符串外换行→空格，字符串内换行保留）并重新排版；
// 编辑期间不重排，避免光标跳动。SNBT 的换行在字符串外等价于空白，因此内容语义不变。
class SnbtEditor {
public:
    static constexpr size_t kRawCap  = 65536;
    static constexpr size_t kDispCap = 196608;

    SnbtEditor() { mDisp.assign(kDispCap, '\0'); }

    void setText(std::string const& raw) {
        mRaw.assign(raw.begin(), raw.begin() + static_cast<long long>(std::min(raw.size(), kRawCap - 1)));
        mBuilt      = false;
        mActiveLast = false;
        mDirty      = false;
    }
    void clear() {
        mRaw.clear();
        mDisp[0]    = '\0';
        mBuilt      = false;
        mActiveLast = false;
        mDirty      = false;
    }
    std::string const& raw() const { return mRaw; }

    // 绘制；返回 true 表示原始文本发生变化（失焦同步后）
    bool draw(char const* id, float height) {
        float const availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
        if (!mActiveLast && (!mBuilt || std::fabs(availW - mWrapW) > 2.0f)) rebuild(availW);

        ImGui::PushID(id);
        bool const edited = ImGui::InputTextMultiline("##snbt", mDisp.data(), mDisp.size(), ImVec2(-1.0f, height), ImGuiInputTextFlags_None);
        bool const active = ImGui::IsItemActive();
        mActiveLast       = active;
        bool changed      = false;
        if (edited) mDirty = true;
        if (!active) {
            if (mDirty || !mBuilt || std::fabs(availW - mWrapW) > 2.0f) {
                std::string const rawNow = unwrapSnbt(mDisp.data());
                if (rawNow != mRaw) {
                    mRaw    = rawNow;
                    changed = true;
                }
                rebuild(availW);
            }
        }
        ImGui::PopID();
        return changed;
    }

private:
    std::string       mRaw;
    std::vector<char> mDisp;
    float             mWrapW      = 0.0f;
    bool              mBuilt      = false;
    bool              mActiveLast = false;
    bool              mDirty      = false;

    static std::string unwrapSnbt(std::string const& disp) {
        std::string out;
        out.reserve(disp.size());
        bool inStr = false;
        char quote = 0;
        bool esc   = false;
        for (char c : disp) {
            if (inStr) {
                out += c;
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == quote) inStr = false;
                continue;
            }
            if (c == '"' || c == '\'') {
                inStr = true;
                quote = c;
                out += c;
                continue;
            }
            if (c == '\r') continue;
            if (c == '\n') {
                out += ' ';
                continue;
            }
            out += c;
        }
        return out;
    }

    static std::string wrapSnbt(std::string const& raw, float maxW) {
        struct Tok {
            std::string s;
            int         kind; // 0=普通 token，1=空白，2=可在其后换行（, { [ } ]）
        };
        std::vector<Tok> toks;
        size_t const     n = raw.size();
        size_t           i = 0;
        while (i < n) {
            char const c = raw[i];
            if (c == '"' || c == '\'') {
                size_t j   = i + 1;
                bool   esc = false;
                while (j < n) {
                    char const d = raw[j];
                    if (esc) esc = false;
                    else if (d == '\\') esc = true;
                    else if (d == c) {
                        ++j;
                        break;
                    }
                    ++j;
                }
                toks.push_back({raw.substr(i, j - i), 0});
                i = j;
                continue;
            }
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                size_t j = i;
                while (j < n && (raw[j] == ' ' || raw[j] == '\t' || raw[j] == '\r' || raw[j] == '\n')) ++j;
                toks.push_back({" ", 1});
                i = j;
                continue;
            }
            if (c == ',' || c == '{' || c == '[' || c == '}' || c == ']') {
                toks.push_back({std::string(1, c), 2});
                ++i;
                continue;
            }
            size_t j = i;
            while (j < n) {
                char const d = raw[j];
                if (d == ' ' || d == '\t' || d == '\r' || d == '\n' || d == '"' || d == '\'' || d == ',' || d == '{' || d == '[' || d == '}' || d == ']') break;
                ++j;
            }
            toks.push_back({raw.substr(i, j - i), 0});
            i = j;
        }

        auto const width = [](std::string const& s) {
            return ImGui::CalcTextSize(s.c_str(), s.c_str() + s.size()).x;
        };
        float const       spaceW = width(" ");
        std::string       out;
        out.reserve(raw.size() + raw.size() / 24 + 8);
        float             colW         = 0.0f;
        bool              canBreak     = true; // 紧接在 , { [ } ] 之后允许直接换行
        bool              pendingSpace = false;
        for (size_t k = 0; k < toks.size(); ++k) {
            Tok const& t = toks[k];
            if (t.kind == 1) {
                pendingSpace = true;
                continue;
            }
            float const tw = width(t.s);
            if (pendingSpace) {
                if (colW > 0.0f && colW + spaceW + tw > maxW) {
                    out += '\n';
                    colW = 0.0f;
                } else if (colW > 0.0f) {
                    out += ' ';
                    colW += spaceW;
                }
                pendingSpace = false;
            } else if (canBreak && colW > 0.0f && colW + tw > maxW) {
                out += '\n';
                colW = 0.0f;
            }
            out += t.s;
            colW += tw;
            canBreak = (t.kind == 2);
        }
        return out;
    }

    void rebuild(float availW) {
        std::string const wrapped = wrapSnbt(mRaw, std::max(80.0f, availW - 28.0f));
        size_t const      n       = std::min(wrapped.size(), kDispCap - 1);
        if (mDisp.size() < kDispCap) mDisp.assign(kDispCap, '\0');
        std::memcpy(mDisp.data(), wrapped.data(), n);
        mDisp[n]    = '\0';
        mWrapW      = availW;
        mBuilt      = true;
        mDirty      = false;
        mActiveLast = false;
    }
};

} // namespace bedieditor
