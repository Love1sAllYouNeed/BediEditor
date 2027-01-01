#include "ui/ChunkPanel.h"
#include "ui/UiHints.h"
#include "ui/UiTheme.h"

#include "ui/MapView.h"
#include "ui/SmoothScroll.h"
#include "ui/UiLayout.h"
#include "world/ChunkOps.h"
#include "world/Snapshots.h"
#include "world/WorldData.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace bedieditor {

namespace {

int const  kHsaTypes[]   = {1, 2, 3, 5};
char const* kHsaNames[]  = {"1 下界要塞", "2 沼泽小屋", "3 海底神殿", "5 掠夺者前哨站"};
int const  kHsaTypeCount = 4;

// 快捷添加 HSA 的目标方块默认值（Bedrock 方块命名空间ID；注意下界砖块在基岩版是单数 minecraft:nether_brick）
char const* defaultHsaBlock(int type) {
    switch (type) {
    case 1: return "minecraft:nether_brick";   // 下界要塞：下界砖块
    case 2: return "minecraft:spruce_planks";  // 女巫小屋：云杉木板
    case 3: return "minecraft:prismarine";     // 海底神殿：海晶石
    case 5: return "minecraft:birch_planks";   // 掠夺者前哨站：白桦木板
    default: return "minecraft:nether_brick";
    }
}
} // namespace

ChunkPanel& ChunkPanel::getInstance() {
    static ChunkPanel instance;
    return instance;
}

void ChunkPanel::draw() {
    auto& w = world();
    if (!w.inWorld) {
        ui::Text("未在世界中。");
        return;
    }
    if (!snap::singlePlayer()) {
        ui::Text("区块/结构/HSA 操作仅支持单人世界（联机暂不支持）。");
        return;
    }

    MapView&           map = MapView::getInstance();
    MapView::Selection sel = map.selection();
    MapView::Picked    pk  = map.picked();

    // ---- 作业状态 ----
    ops::Status st = ops::status();
    if (st.running) {
        ui::Text("正在执行：%s", st.label.c_str());
        ImGui::ProgressBar(st.progress, ImVec2(-1.0f, 0.0f));
    } else if (!st.message.empty()) {
        // 长结果自动换行，避免被窗口右边缘截断（读取 HSA / 群系 / 结构等长文案）
        ImVec4 const col = st.error ? UiTheme::getInstance().errText() : UiTheme::getInstance().okText();
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(st.message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    ImGui::Separator();

    // ---- 当前操作区块 ----
    // 多选框（加选/减选多次）时，选区紧包围框中心可能落在两个选框之间（例如 (15,9)），
    // 既不是任何一个选框的区块；HSA 读取 / 整区块批量按「最近一次加选框」定位，避免读错区块/覆盖中间区域。
    auto const   selOps   = map.selectionOps();
    SelOp const* recentOp = nullptr;
    for (auto const& o : selOps) {
        if (o.add) recentOp = &o;
    }
    if (!recentOp && !selOps.empty()) recentOp = &selOps.back();
    int     curCx = 0, curCz = 0;
    bool    haveCur = false;
    SelRect curRect{};
    bool    haveRect = false;
    if (recentOp) {
        curRect  = recentOp->r;
        haveRect = true;
        // 选区中心：先取 X/Z 中点再换算区块（注意不能把 x1+x2 直接 >>4，那会把区块坐标翻倍）
        int midX = (curRect.x1 + curRect.x2) / 2;
        int midZ = (curRect.z1 + curRect.z2) / 2;
        curCx    = midX >> 4;
        curCz    = midZ >> 4;
        haveCur  = true;
        if (selOps.size() > 1) {
            ui::Text(
                "当前区块：(%d, %d)（来自最近一次选框中心 %d, %d；共 %zu 个选框操作，HSA 读取/整区块批量按最近一次选框定位）",
                curCx, curCz, midX, midZ, selOps.size()
            );
        } else {
            ui::Text("当前区块：(%d, %d)（来自选框中心 %d, %d）", curCx, curCz, midX, midZ);
        }
    } else if (pk.valid) {
        curCx   = pk.x >> 4;
        curCz   = pk.z >> 4;
        haveCur = true;
        ui::Text("当前区块：(%d, %d)（来自选中方块）", curCx, curCz);
    } else {
        ui::TextColored(UiTheme::getInstance().errText(), "当前区块：无（先在地图框选或用准星方块定位）");
    }
    int pcx = static_cast<int>(std::floor(w.playerX / 16.0f));
    int pcz = static_cast<int>(std::floor(w.playerZ / 16.0f));
    ui::Text("玩家所在区块：(%d, %d)   维度：%d", pcx, pcz, w.dimId);

    // 探测当前区块是否已在服务端加载（只有已加载区块才能复制/粘贴/HSA 编辑）
    static int            s_probeCounter = 0;
    static int            s_probeCx = 0, s_probeCz = 0;
    ++s_probeCounter;
    if (haveCur && (s_probeCounter % 20 == 0 || s_probeCx != curCx || s_probeCz != curCz)) {
        s_probeCx = curCx;
        s_probeCz = curCz;
        ops::requestProbe(curCx, curCz, w.dimId);
    }
    ops::ProbeInfo pr = ops::probe();
    if (haveCur) {
        if (pr.valid && pr.cx == curCx && pr.cz == curCz) {
            if (pr.loaded) {
                ui::TextColored(UiTheme::getInstance().okText(), "  当前区块已加载 ✓");
            } else {
                ui::TextColored(
                    UiTheme::getInstance().errText(),
                    "  当前区块未加载 ✗（距玩家太远，服务端只加载玩家周围约 10 区块；请走近该区域再操作）"
                );
            }
        } else {
            ui::TextDisabled("  正在检测当前区块是否已加载…");
        }
    }

    static bool s_entities = true;
    ui::Checkbox("粘贴时生成实体", &s_entities);
    ImGui::SameLine();
    static bool s_withHsa = true;
    ui::Checkbox("粘贴时同时复制 HSA", &s_withHsa);
    hints::tipLast("HSA 相对位置不变，替换目标原有 HSA；玩家不会被复制。");
    if (hints::inlineDesc()) {
        ui::TextDisabled("（HSA 相对位置不变，替换目标原有 HSA；玩家不会被复制）");
    }

    // ---- 复制 / 粘贴 ----
    if (ui::Button("复制当前区块（全高）")) {
        if (haveCur) ops::requestChunkCopy(curCx, curCz, w.dimId);
    }
    hints::tipLast("复制当前区块（16×16 全高，含方块 / 方块实体 / 实体与 HSA）到剪贴板。");
    ImGui::SameLine();
    if (ui::Button("粘贴到当前区块")) {
        if (haveCur) ops::requestChunkPaste(curCx, curCz, w.dimId, s_entities, s_withHsa);
    }
    ImGui::SameLine();
    if (ui::Button("粘贴到玩家所在区块")) {
        ops::requestChunkPaste(pcx, pcz, w.dimId, s_entities, s_withHsa);
    }
    ui::TextDisabled("%s", ops::clipboardInfo().c_str());

    // ---- 剪贴板文件 ----
    ImGui::Separator();
    ui::Text("区块剪贴板文件（mods/BediEditor/chunks/，可用于跨存档复制）：");
    static char s_chunkName[128] = {};
    ImGui::SetNextItemWidth(240.0f);
    ui::InputTextWithHint("##chunkName", "文件名（留空自动命名 chunk_时间）", s_chunkName, sizeof(s_chunkName));
    ImGui::SameLine();
    if (ui::Button("保存剪贴板到文件") && ops::clipboardValid()) {
        ops::requestClipboardSave(s_chunkName);
    }

    static int s_selFile = -1;
    std::vector<std::string> cfiles = ops::listChunkFiles();
    if (cfiles.empty()) {
        ui::TextDisabled("  chunks 目录下还没有文件。");
    } else {
        if (s_selFile >= static_cast<int>(cfiles.size())) s_selFile = static_cast<int>(cfiles.size()) - 1;
        if (s_selFile < 0) s_selFile = 0;
        std::vector<char const*> items;
        items.reserve(cfiles.size());
        for (auto const& f : cfiles) items.push_back(f.c_str());
        // 列表宽度自适应：宽窗口 420 px，窄窗口不超出内容区（避免被右侧边框裁掉）
        ImGui::SetNextItemWidth(std::min(420.0f, std::max(120.0f, ImGui::GetContentRegionAvail().x)));
        ImGui::ListBox("##chunkFiles", &s_selFile, items.data(), static_cast<int>(items.size()), std::min<int>(static_cast<int>(items.size()), 5));
        if (ui::Button("加载到剪贴板") && s_selFile >= 0 && s_selFile < static_cast<int>(cfiles.size())) {
            ops::requestClipboardLoad(cfiles[s_selFile]);
        }
        hints::tipLast("加载到剪贴板后，点上面「粘贴到当前区块 / 粘贴到玩家所在区块」");
        if (hints::inlineDesc()) {
            ImGui::SameLine();
            ui::TextDisabled("加载后点上面「粘贴到…」");
        }
    }

    // ---- HSA 编辑 ----
    ImGui::Separator();
    ui::Text("HSA（硬编码出生区域 / 结构刷怪点）编辑：");
    if (hints::inlineDesc()) {
        ui::TextDisabled("（机制与刷新点规则见「关于」页）");
    } else {
        hints::hintIcon("HSA 机制、刷新点规则、复制粘贴与各类限制详见「关于」页。", "##hsaHelp");
    }
    if (ui::Button("读取当前区块 HSA")) {
        if (haveCur) ops::requestHsaRead(curCx, curCz, w.dimId);
    }
    ImGui::SameLine();
    if (ui::Button("扫描附近 HSA（半径 8）")) {
        if (haveCur) ops::requestHsaScan(curCx, curCz, w.dimId, 8);
    }
    hints::tipLast("扫描附近含 HSA 的区块（半径 8 区块）；数据来源：LevelDB 57 号键 / 区块内存。");
    if (hints::inlineDesc()) {
        ui::TextDisabled("（来源：LevelDB 57 号键 / 区块内存）");
    }

    // 扫描结果：列出附近含 HSA 的区块，一键选中并读取
    static uint64_t                      s_scanSeen = 0;
    static std::vector<ops::HsaChunkHit> s_scanHits;
    uint64_t                             scanGen = ops::hsaScanGeneration();
    if (scanGen != s_scanSeen) {
        s_scanSeen = scanGen;
        s_scanHits = ops::hsaScan();
    }
    if (!s_scanHits.empty()) {
        ui::Text("附近含 HSA 的区块（点「选中并读取」；可滚动）：");
        float const scanH = std::min(150.0f, 28.0f + 24.0f * static_cast<float>(s_scanHits.size()));
        static smooth::ScrollState s_scanScroll;
        s_scanScroll.preBegin(ImGui::GetIO().MouseWheel, smooth::wheelBlocked());
        ImGui::BeginChild("##hsaScanHits", ImVec2(-1.0f, scanH), true);
        s_scanScroll.postBegin();
        for (auto const& h : s_scanHits) {
            ImGui::PushID(h.cx * 100003 + h.cz);
            char line[160];
            std::snprintf(line, sizeof(line), "区块 (%d, %d)：%d 个 HSA 区域", h.cx, h.cz, h.boxes);
            ImGui::Bullet();
            // Bullet() 之后仍在同一行：按剩余宽度决定「选中并读取」是否跟在文字后面（放不下就换行）
            float const availW = ImGui::GetContentRegionAvail().x;
            float const labelW = ImGui::CalcTextSize(line).x;
            float const btnW   = ui::buttonWidthOf("选中并读取");
            bool const  sameRow = labelW + btnW + ImGui::GetStyle().ItemSpacing.x <= availW;
            ui::Text("%s", line);
            if (sameRow) ImGui::SameLine();
            if (ui::SmallButton("选中并读取")) {
                map.setSelection(h.cx * 16, h.cz * 16, h.cx * 16 + 15, h.cz * 16 + 15);
                map.selectBlock(h.cx * 16 + 8, 0, h.cz * 16 + 8);
                ops::requestHsaRead(h.cx, h.cz, w.dimId);
            }
            ImGui::PopID();
        }
        s_scanScroll.postContent(
            ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup),
            ImGui::GetScrollMaxY()
        );
        ImGui::EndChild();
    }

    // 新增 HSA：① 在选中方块处新增（刷新点 = 选中方块上方 yOff 格，默认 +1）；② 批量整区块
    {
        static int  s_newType = 1; // 主世界默认「2 沼泽小屋（女巫塔）」；下界自动默认「1 下界要塞」
        static int  s_lastDim = -999;
        static int  s_half    = 8; // 盒子半宽/半高：8 → 16×16×16 立方体，以刷新点为中心
        static int  s_yOff    = 1; // 刷新点 = 选中方块 y + Y 偏移（默认 +1：站在选中方块上面）
        static bool s_dup     = false; // 重复添加 HSA：false=替换目标区块原有 HSA；true=保留原有并原地追加（允许重复叠加）
        static char s_targetBlock[64] = "minecraft:nether_brick"; // 快捷添加：目标方块 Name（可修改，可恢复当前类型默认）
        // 切换维度时给对应维度的默认类型：下界只有「1 下界要塞」会在下界生效；2/3/5 是主世界结构
        if (s_lastDim != w.dimId) {
            s_lastDim = w.dimId;
            s_newType = (w.dimId == 1) ? 0 : 1;
            std::snprintf(s_targetBlock, sizeof(s_targetBlock), "%s", defaultHsaBlock(kHsaTypes[s_newType]));
        }
        int const   halfClamp = std::clamp(s_half, 1, 64);
        int const   yOffClamp = std::clamp(s_yOff, -64, 64);
        int const   selTypeVal = kHsaTypes[std::clamp(s_newType, 0, kHsaTypeCount - 1)];

        {
            char const* const dupHint =
                "不勾选（默认）：先替换目标区块原有 HSA，再添加本次 HSA；勾选：保留原有 HSA，直接原地追加（允许相同/重复盒子叠加，读取列表与 CoralFans 等工具中可见多个）。"
                "对「在选中方块加 HSA」「多选方块批量加 HSA」「整区块批量 HSA」「快捷添加 HSA（目标方块上方）」均生效；区块粘贴仍按原规则替换目标 HSA。"
                "重复盒子会按位置相邻分组写入（相同盒子连续排列），便于 CoralFans /hsa list 查看每个位置的多个叠加上限。";
            ui::Checkbox("重复添加 HSA", &s_dup);
            hints::tipLast(dupHint);
            if (hints::inlineDesc()) {
                ImGui::SameLine();
                ui::TextDisabled("（不勾选=替换原有 HSA；勾选=保留原有并原地追加、允许重复叠加）");
            } else {
                ImGui::SameLine();
                ui::wrapIfNeeded(ImGui::CalcTextSize("(?)").x + 4.0f);
                hints::hintIcon(dupHint, "##hsaDupHelp");
            }
        }

        ImGui::SetNextItemWidth(180.0f);
        if (ui::Combo("新增类型", &s_newType, kHsaNames, kHsaTypeCount)) {
            std::snprintf(s_targetBlock, sizeof(s_targetBlock), "%s", defaultHsaBlock(kHsaTypes[std::clamp(s_newType, 0, kHsaTypeCount - 1)]));
        }
        {
            char const* typeHint = w.dimId == 1
                ? "下界：只有「1 下界要塞」会生成下界要塞的刷怪点；2 沼泽小屋 / 3 海底神殿 / 5 掠夺者前哨站 仅对应主世界结构。"
                : "主世界：2 沼泽小屋 / 3 海底神殿 / 5 掠夺者前哨站 对应主世界结构；1 下界要塞 用于下界。";
            hints::tipLast(typeHint);
            if (hints::inlineDesc()) ui::TextDisabled("%s", typeHint);
        }
        if (w.dimId == 1 && selTypeVal != 1) {
            ui::TextColored(
                UiTheme::getInstance().errText(),
                "当前类型「%s」通常不会在下界生效；下界请选「1 下界要塞」。",
                kHsaNames[std::clamp(s_newType, 0, kHsaTypeCount - 1)]
            );
        }

        // 半宽 / Y 偏移 / 单点新增：独立成行，窄窗口自动换行（不再跟在「新增类型」/维度提示后面）
        ImGui::SetNextItemWidth(110.0f);
        ui::InputInt("半宽", &s_half, 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.0f);
        ui::InputInt("Y偏移", &s_yOff, 0);
        ImGui::SameLine();
        if (ui::Button("在选中方块加 HSA")) {
            if (pk.valid) {
                ops::requestHsaAddAt(
                    pk.x,
                    pk.y,
                    pk.z,
                    halfClamp,
                    yOffClamp,
                    w.dimId,
                    selTypeVal,
                    s_dup
                );
            }
        }
        hints::tipLast("在选中方块位置新增 HSA：刷新点 = 选中方块上方 Y偏移 格（默认 +1，即方块顶面西北角）；盒子边长 2×半宽（默认 8 → 16×16×16）以刷新点为中心；按「重复添加 HSA」决定替换或原地追加。");
        if (pk.valid) {
            ui::TextDisabled(
                "刷新点 = (%d, %d, %d)（选中方块顶面）；盒子 %d³ 以刷新点为中心",
                pk.x,
                pk.y + yOffClamp,
                pk.z,
                halfClamp * 2
            );
        } else {
            if (hints::inlineDesc()) {
                ui::TextDisabled("（先在地图右键点一个方块 / 用「准星方块」选中位置）");
            } else {
                ui::TextDisabled("（未选中位置）");
                hints::tipLast("先在地图右键点一个方块，或用「准星方块」选中位置。");
            }
        }

        // 地图多点选择（Ctrl+右键）→ 批量添加刷怪点
        {
            std::vector<MapView::MultiPick> const mps     = map.multiPoints();
            int const                             multiN  = static_cast<int>(mps.size());
            if (ui::Button("多选方块批量加 HSA")) {
                if (multiN > 0) {
                    std::vector<ops::HsaPoint> pts;
                    pts.reserve(mps.size());
                    for (auto const& mp : mps) pts.push_back(ops::HsaPoint{mp.x, mp.y, mp.z});
                    ops::requestHsaAddAtMany(pts, halfClamp, yOffClamp, w.dimId, selTypeVal, s_dup);
                }
            }
            hints::tipLast("批量添加 HSA 到地图多选的方块：按当前类型 / 半宽 / Y偏移，给每个多选方块（橙色点）上方加刷新点（按区块分组；按「重复添加 HSA」决定替换或原地追加）。");
            ImGui::SameLine();
            if (multiN > 0) {
                char msg[96];
                std::snprintf(msg, sizeof(msg), "已多选 %d 个方块（Ctrl+右键继续添加/取消）", multiN);
                float const availW = ImGui::GetContentRegionAvail().x;
                float const msgW   = ImGui::CalcTextSize(msg).x;
                float const btnW   = ui::buttonWidthOf("清除多选");
                bool const  sameRow = msgW + btnW + ImGui::GetStyle().ItemSpacing.x <= availW;
                ui::Text("%s", msg);
                if (sameRow) ImGui::SameLine();
                if (ui::SmallButton("清除多选")) map.clearMulti();
            } else {
                if (hints::inlineDesc()) {
                    ui::TextDisabled("（Ctrl+右键点击地图可多选方块，再点取消）");
                } else {
                    ui::wrapIfNeeded(ImGui::CalcTextSize("(?)").x + 4.0f);
                    hints::hintIcon("Ctrl+右键点击地图可切换多选方块；Ctrl+右键拖动可连续多选（沿路径添加橙色点，不再加选框）；再点已选方块取消。批量添加 HSA 会给每个多选方块加一个刷新点。", "##multiPickHint");
                }
            }
        }

        // 快捷添加：选区每列可见顶面为目标方块时，在其上方添加 HSA 刷新点
        {
            ImGui::Separator();
            ui::Text("快捷添加（目标方块上方）");
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("目标方块：");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(240.0f);
            ui::InputTextWithHint("##hsaQuickBlock", "Name，如 minecraft:gold_block", s_targetBlock, sizeof(s_targetBlock));
            char const* const blockHint =
                "目标方块 Name（命名空间ID，可修改；如 minecraft:gold_block 金块）。默认随新增类型变化："
                "下界要塞=下界砖块(minecraft:nether_brick)、女巫小屋=云杉木板(minecraft:spruce_planks)、"
                "海底神殿=海晶石(minecraft:prismarine)、掠夺者前哨站=白桦木板(minecraft:birch_planks)；点「恢复默认方块」还原。"
                "扫描规则与地图同层：主世界取高度图地表方块，下界从玩家所在层向下找第一个可见方块；该列顶面方块 == 目标方块时，"
                "在其上方 Y偏移 格添加刷新点（盒子半宽/类型/重复添加 同上）。只修改匹配到目标方块的区块；未匹配的区块原有 HSA 不动。";
            hints::tipLast(blockHint);
            if (ui::SmallButton("恢复默认方块")) {
                std::snprintf(s_targetBlock, sizeof(s_targetBlock), "%s", defaultHsaBlock(selTypeVal));
            }
            hints::tipLast("恢复为当前新增类型的默认目标方块");
            if (hints::inlineDesc()) {
                ui::TextDisabled("（默认：下界要塞=下界砖块、女巫小屋=云杉木板、海底神殿=海晶石、掠夺者前哨站=白桦木板；可改为金块等任意方块 Name）");
            }
            if (ui::Button("快捷添加 HSA（目标方块上方）")) {
                if (sel.valid) {
                    std::string block = s_targetBlock;
                    // 去空白、转小写、补命名空间
                    std::string norm;
                    for (char ch : block) {
                        if (ch != ' ' && ch != '\t') norm.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                    }
                    if (!norm.empty() && norm.find(':') == std::string::npos) norm = "minecraft:" + norm;
                    if (!norm.empty()) {
                        ops::requestHsaBlockAdd(sel.x1, sel.z1, sel.x2, sel.z2, w.dimId, selTypeVal, halfClamp, yOffClamp, norm, s_dup);
                    }
                }
            }
            hints::tipLast("在选区每列顶面方块 == 目标方块的位置上方添加 HSA 刷新点（与地图同层；按「重复添加 HSA」决定替换/原地追加；只改匹配到的区块）");
            if (sel.valid) {
                ui::TextDisabled(
                    "选区 (%d, %d)-(%d, %d)：顶面方块为「%s」的列 → 上方 Y偏移 %d 格加刷新点；盒子 %d³",
                    sel.x1, sel.z1, sel.x2, sel.z2, s_targetBlock, yOffClamp, halfClamp * 2
                );
            } else {
                ui::TextDisabled("（先在地图框选一个区域，再点快捷添加；目标方块可改成金块等任意方块 Name）");
            }
            ImGui::Separator();
        }

        if (ui::Button("整区块批量 HSA")) {
            if (haveCur) {
                int bx1, bz1, bx2, bz2;
                if (haveRect) {
                    // 多选框时只按最近一次加选框（与「当前区块」一致），避免把两个选框之间的大片区域也加上 HSA
                    bx1 = curRect.x1;
                    bz1 = curRect.z1;
                    bx2 = curRect.x2;
                    bz2 = curRect.z2;
                } else {
                    bx1 = curCx * 16;
                    bz1 = curCz * 16;
                    bx2 = bx1 + 15;
                    bz2 = bz1 + 15;
                }
                ops::requestHsaBatchAdd(bx1, bz1, bx2, bz2, w.dimId, selTypeVal, s_dup);
            }
        }
        hints::tipLast("给选区覆盖的每个区块添加整区块 HSA（满区块）；刷新点 = 区块中心列地表上方一格（下界以玩家当前高度为准，取玩家所在层向下最高方块）；多选框时按最近一次选框定位；按上方「重复添加 HSA」决定替换还是原地追加。");
        if (hints::inlineDesc()) {
            ImGui::SameLine();
            ui::TextDisabled("（满区块；刷新点 = 区块中心地表上方一格）");
        }
    }

    ops::HsaState hsa = ops::hsa();
    static std::vector<ops::HsaBox> s_boxes;
    static uint64_t                 s_seenGen = 0;
    static int                      s_curCx   = 0;
    static int                      s_curCz   = 0;
    static int                      s_typeIdx = 0;

    if (hsa.generation != s_seenGen) {
        s_seenGen = hsa.generation;
        s_curCx   = hsa.cx;
        s_curCz   = hsa.cz;
        s_boxes   = hsa.boxes;
    }

    bool sameChunk = hsa.valid && haveCur && hsa.cx == curCx && hsa.cz == curCz;
    if (sameChunk) {
        int dupCount = 0;
        for (size_t i = 0; i < s_boxes.size(); ++i) {
            for (size_t j = 0; j < i; ++j) {
                auto const& a = s_boxes[i];
                auto const& b = s_boxes[j];
                if (a.x1 == b.x1 && a.y1 == b.y1 && a.z1 == b.z1 && a.x2 == b.x2 && a.y2 == b.y2 && a.z2 == b.z2
                    && a.type == b.type) {
                    ++dupCount;
                    break;
                }
            }
        }
        std::string hdr = "区块 (" + std::to_string(s_curCx) + ", " + std::to_string(s_curCz) + ") 当前有 "
                        + std::to_string(s_boxes.size()) + " 个 HSA 区域";
        if (dupCount > 0) hdr += "（含 " + std::to_string(dupCount) + " 个重复叠加）";
        hdr += "：";
        ui::Text("%s", hdr.c_str());
        if (hints::inlineDesc()) {
            ui::TextDisabled("（列表可滚动；拖动下方分隔条调整高度，双击恢复默认 200 px）");
        } else {
            hints::hintIcon(
                "读取结果在滚动列表中显示（像群系列表）；拖动列表下方分隔条调整高度，双击恢复默认 200 px（也可在设置页 → 布局 → HSA 列表高度调整）。"
                "重复添加的相同盒子会逐个列出，标题显示重复数量。",
                "##hsaListHelp"
            );
        }

        UiTheme&    theme = UiTheme::getInstance();
        float const listH = std::clamp(theme.settings().hsaListHeight, UiTheme::kMinHsaListHeight, UiTheme::kMaxHsaListHeight);
        static smooth::ScrollState s_boxScroll;
        s_boxScroll.preBegin(ImGui::GetIO().MouseWheel, smooth::wheelBlocked());
        ImGui::BeginChild("##hsaBoxList", ImVec2(-1.0f, listH), true);
        s_boxScroll.postBegin();
        int removeAt = -1;
        if (s_boxes.empty()) {
            ui::TextDisabled("该区块没有 HSA 区域（可用下方「添加 HSA 区域」后再保存）");
        }
        for (int i = 0; i < static_cast<int>(s_boxes.size()); ++i) {
            auto& b = s_boxes[i];
            ImGui::PushID(i);
            ImGui::AlignTextToFramePadding();
            ui::Text("#%d", i + 1);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(62.0f);
            ui::InputInt("x1", &b.x1, 0);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(62.0f);
            ui::InputInt("y1", &b.y1, 0);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(62.0f);
            ui::InputInt("z1", &b.z1, 0);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(62.0f);
            ui::InputInt("x2", &b.x2, 0);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(62.0f);
            ui::InputInt("y2", &b.y2, 0);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(62.0f);
            ui::InputInt("z2", &b.z2, 0);
            ImGui::SameLine();

            int tidx = 0;
            for (int k = 0; k < kHsaTypeCount; ++k) {
                if (kHsaTypes[k] == b.type) {
                    tidx = k;
                    break;
                }
            }
            ImGui::SetNextItemWidth(130.0f);
            if (ui::Combo("类型", &tidx, kHsaNames, kHsaTypeCount)) {
                b.type = kHsaTypes[tidx];
            }
            ImGui::SameLine();
            if (ui::SmallButton("删除")) removeAt = i;
            ImGui::PopID();
        }
        s_boxScroll.postContent(
            ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup),
            ImGui::GetScrollMaxY()
        );
        ImGui::EndChild();
        if (removeAt >= 0) {
            s_boxes.erase(s_boxes.begin() + removeAt);
        }

        // ---- HSA 读取列表高度拖拽分隔条（与群系列表一致）----
        {
            ImVec2 const p0 = ImGui::GetCursorScreenPos();
            float const  w  = ImGui::GetContentRegionAvail().x;
            ImGui::InvisibleButton("##hsaListSplitter", ImVec2(w, 9.0f));
            bool const hovered = ImGui::IsItemHovered();
            bool const active  = ImGui::IsItemActive();
            if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                theme.settings().hsaListHeight = 200.0f; // 双击恢复默认高度
                theme.commit();
            } else if (active) {
                float const ny = std::clamp(listH + ImGui::GetIO().MouseDelta.y, UiTheme::kMinHsaListHeight, UiTheme::kMaxHsaListHeight);
                if (ny != theme.settings().hsaListHeight) theme.settings().hsaListHeight = ny;
            }
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float const cx = p0.x + w * 0.5f;
            ImVec4 const grip = (hovered || active) ? theme.accent() : ImGui::GetStyleColorVec4(ImGuiCol_Separator);
            ImU32 const  gc   = ImGui::GetColorU32(grip);
            for (int i = -1; i <= 1; ++i) {
                float const gx = cx + static_cast<float>(i) * 7.0f;
                dl->AddRectFilled(ImVec2(gx - 2.0f, p0.y + 3.5f), ImVec2(gx + 2.0f, p0.y + 5.2f), gc, 1.0f);
            }
            if (hovered && !active) hints::tooltip("拖动调整 HSA 列表高度；双击恢复默认 200 px（也可在设置页 → 布局 → HSA 列表高度调整）");
            static bool s_hsaDragWasActive = false;
            if (s_hsaDragWasActive && !active) theme.commit(); // 松手后保存
            s_hsaDragWasActive = active;
        }

        if (ui::Button("添加 HSA 区域")) {
            ops::HsaBox b;
            // Y 默认以“选中方块上方一格”为中心 ±8（与「在选中方块加 HSA」的刷新点逻辑一致；可在列表里改）
            int const sy = pk.valid ? pk.y + 1 : 64;
            if (sel.valid) {
                // 默认覆盖选区（地图 X/Z）
                b.x1 = sel.x1;
                b.z1 = sel.z1;
                b.x2 = sel.x2;
                b.z2 = sel.z2;
                b.y1 = sy - 8;
                b.y2 = sy + 7;
            } else if (pk.valid) {
                b.x1 = (pk.x & ~15);
                b.z1 = (pk.z & ~15);
                b.x2 = b.x1 + 15;
                b.z2 = b.z1 + 15;
                b.y1 = sy - 8;
                b.y2 = sy + 7;
            } else {
                b.x1 = 0;
                b.z1 = 0;
                b.x2 = 15;
                b.z2 = 15;
                b.y1 = 0;
                b.y2 = 127;
            }
            b.type = kHsaTypes[std::clamp(s_typeIdx, 0, kHsaTypeCount - 1)];
            s_boxes.push_back(b);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(140.0f);
        ui::Combo("新区域类型", &s_typeIdx, kHsaNames, kHsaTypeCount);
        ImGui::SameLine();
        if (ui::Button("保存 HSA 到当前区块")) {
            ops::requestHsaSave(curCx, curCz, w.dimId, s_boxes);
        }
    } else if (hsa.valid) {
        ui::TextDisabled(
            "（上次读取的是区块 (%d, %d)，与当前区块不同；请点「读取当前区块 HSA」）",
            hsa.cx,
            hsa.cz
        );
    } else {
        ui::TextDisabled("（尚未读取：点「读取当前区块 HSA」）");
    }

    ImGui::Separator();
    if (hints::inlineDesc()) ui::TextDisabled("HSA 机制、刷新点规则、复制粘贴与各类限制详见「关于」页。");
}

} // namespace bedieditor
