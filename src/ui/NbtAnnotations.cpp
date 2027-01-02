#include "ui/NbtAnnotations.h"

#include <array>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace bedieditor::nbtzh {

namespace {

using Segs = std::vector<std::string_view>;

Segs splitPath(std::string_view path) {
    Segs out;
    size_t pos = 0;
    while (pos <= path.size()) {
        size_t const next = path.find('/', pos);
        if (next == std::string_view::npos) {
            out.push_back(path.substr(pos));
            break;
        }
        out.push_back(path.substr(pos, next - pos));
        pos = next + 1;
    }
    return out;
}

bool hasSeg(Segs const& segs, std::string_view key) {
    for (auto const& s : segs) {
        if (s == key) return true;
    }
    return false;
}

bool hasSegExceptLast(Segs const& segs, std::string_view key) {
    for (size_t i = 0; i + 1 < segs.size(); ++i) {
        if (segs[i] == key) return true;
    }
    return false;
}

int parseIdx(std::string_view s) {
    int n = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return -1;
        n = n * 10 + (c - '0');
        if (n > 100000) return -1;
    }
    return s.empty() ? -1 : n;
}

Info const* findBase(std::string_view key) {
    // 常见 NBT 标签中文注解；详细说明参考 Minecraft Wiki《基岩版存档格式》。
    static std::unordered_map<std::string_view, Info> const kMap = [] {
        std::unordered_map<std::string_view, Info> m;
        auto add = [&](char const* k, char const* s, char const* d) { m.emplace(std::string_view(k), Info{s, d}); };

        // ---- 实体共通（基岩版存档格式/实体格式）----
        add("identifier", "实体ID", "实体的命名空间ID（如 minecraft:pig）。");
        add("definitions", "定义列表", "此实体的命名空间ID及其当前和之前的定义组件群（可能不存在）。");
        add("UniqueID", "唯一ID", "实体的唯一ID（64位整数）。");
        add("Pos", "坐标", "实体当前位置 [X, Y, Z]，单位方块。");
        add("Rotation", "朝向", "实体朝向 [偏航, 俯仰]（列表）：偏航为绕Y轴顺时针角度（正南=0，≤360°）；俯仰水平为0、向下为正（±90°）。");
        add("Motion", "速度", "实体当前速度 [dX, dY, dZ]，单位米/刻。");
        add("CustomName", "自定义名称", "实体 / 方块实体的自定义名称。");
        add("CustomNameVisible", "始终显示名称", "为 true 且实体有自定义名称时，名称始终显示在实体顶部。");
        add("LastDimensionId", "上次维度ID", "未知（可能不存在）。");
        add("FallDistance", "坠落高度", "实体坠落高度，越大受到的坠落伤害越大。");
        add("Fire", "着火刻数", "实体身上火焰熄灭前的刻数，0 表示未着火（-1 表示免疫火焰）。");
        add("OnGround", "在地面", "实体接触地面时为 true。");
        add("Invulnerable", "无敌", "实体是否免疫伤害（创造模式玩家仍可伤害）。");
        add("PortalCooldown", "传送门冷却", "实体可通过下界传送门传送回来的刻数：传送后从 300 刻（15秒）倒数至 0。");
        add("IsGlobal", "全局实体", "全局实体（闪电、末影龙等）为 true。");
        add("IsAutonomous", "自治实体", "自治型实体时为 true。");
        add("LinksTag", "连接标签", "实体的连接关系（可能不存在）：entityID / LinkID。");
        add("LootDropped", "已掉落战利品", "是否允许实体从战利品表掉落战利品。");
        add("Color", "颜色", "实体品种 / 颜色（猫、马、热带鱼等使用），默认 0。");
        add("Color2", "斑纹颜色", "实体斑纹颜色（仅热带鱼使用），默认 0。");
        add("Strength", "强度", "羊驼的强度值。");
        add("StrengthMax", "最大强度", "羊驼的最大强度值。");
        add("Sheared", "已剪毛", "实体被剪去羊毛时为 true。");
        add("IsIllagerCaptain", "袭击队长", "实体是否作为袭击队长生成。");
        add("OwnerNew", "主人ID", "拥有该实体的玩家/实体唯一ID（默认 -1）。");
        add("Owner", "主人ID", "主人 / 所有者的实体唯一ID。");
        add("Sitting", "坐下", "实体坐下时为 true。");
        add("IsBaby", "幼年", "实体处于幼年状态时为 true。");
        add("IsTamed", "已驯服", "实体被驯服时为 true。");
        add("IsTrusting", "信任", "实体信任玩家时为 true。");
        add("IsOrphaned", "孤儿", "幼年实体没有可跟随的成年实体时为 true。");
        add("IsAngry", "愤怒", "实体发怒时为 true（如敌对状态的狼）。");
        add("IsOutOfControl", "失控", "实体不受控制（船等载具使用）。");
        add("Variant", "变种", "控制实体变种（猫、马、狐狸等）。");
        add("MarkVariant", "标记变种", "控制实体标记变种（村民着装等）。");
        add("Saddled", "已装鞍", "实体被装上鞍时为 true。");
        add("Chested", "已装箱", "实体被装上箱子时为 true。");
        add("ShowBottom", "显示底座", "末地水晶底部展示基岩基座时为 true。");
        add("IsGliding", "滑翔", "实体使用鞘翅滑翔时为 true。");
        add("IsSwimming", "游泳", "实体正在游泳时为 true。");
        add("IsEating", "进食", "实体正在进食时为 true。");
        add("IsScared", "受惊", "实体受到惊吓时为 true。");
        add("IsStunned", "眩晕", "劫掠兽眩晕时为 true。");
        add("IsRoaring", "咆哮", "劫掠兽咆哮时为 true。");
        add("SkinID", "皮肤ID", "村民 / 僵尸村民的皮肤ID，默认 0。");
        add("Persistent", "持久", "是否为持久性生物（不会自然消失）。");
        add("Tags", "记分板标签", "实体的记分板标签列表（字符串）。");
        add("limitedLife", "剩余寿命", "实体消失前的剩余刻数（唤魔者尖牙等使用，其余为 0）。");
        add("LeasherID", "牵引者ID", "用拴绳牵引该实体的实体唯一ID；没有牵引者时为 -1。");
        add("TradeTier", "交易等级", "交易者的交易等级（可能不存在）。");
        add("TradeExperience", "交易经验", "交易者的交易经验值（可能不存在）。");
        add("canPickupItems", "可拾取物品", "实体可以捡起物品时为 true。");
        add("hasSetCanPickupItems", "已设置拾取", "游戏已设置 canPickupItems 后为 true。");
        add("Mainhand", "主手物品", "实体主手持有的物品堆叠。");
        add("Offhand", "副手物品", "实体副手持有的物品堆叠。");
        add("ItemInHand", "手持物品", "实体手持的物品堆叠（可能不存在）。");
        add("Armor", "盔甲", "实体 / 玩家的盔甲槽物品列表。");
        add("Inventory", "物品栏", "玩家 / 容器的物品栏列表（每项含 Slot、Name、Count 等）。");
        add("EnderChestInventory", "末影箱", "玩家的末影箱物品栏数据。");
        add("ActiveEffects", "状态效果", "实体身上的状态效果列表（Id / Amplifier / Duration 等）。");
        add("Attributes", "属性", "实体属性列表（生命值、移动速度等；Name / Current / Max 等）。");
        add("Recipes", "交易配方", "村民可交易条目列表（buyA / buyB / sell / maxUses 等）。");
        add("Offers", "交易数据", "村民交易数据（通常包含 Recipes 列表）。");
        add("Health", "生命值", "实体的当前生命值。");
        add("Hunger", "饥饿值", "玩家 / 生物的饥饿值（0–20）。");
        add("Air", "氧气值", "水下剩余氧气刻数（-20 表示正在溺水）。");
        add("BodyRot", "身体朝向", "实体身体 / 头部朝向角度。");
        add("Dead", "已死亡", "实体已死亡时为 true。");
        add("DeathTime", "死亡时间", "死亡后经过的刻数。");
        add("HurtTime", "受伤时间", "受伤后经过的刻数。");
        add("Profession", "职业", "村民的职业（旧版字段）。");
        add("Willing", "愿意繁殖", "村民愿意交配时为 true。");
        add("Offers", "交易数据", "村民交易数据。");
        add("SpawnedByNight", "夜间生成", "敌对生物在夜间生成时为 true。");
        add("limitedLife", "剩余寿命", "实体消失前的剩余刻数。");

        // ---- 玩家附加（基岩版存档格式/实体格式#玩家）----
        add("format_version", "格式版本", "NBT 的格式版本号。");
        add("SelectedInventorySlot", "选中槽位", "物品栏内被选中的快捷栏槽位（0–8）。");
        add("SelectedContainerId", "选中容器ID", "未知。");
        add("Sleeping", "睡觉中", "玩家正在睡觉时为 true。");
        add("SleepTimer", "入睡时间", "玩家上床后经过的刻数：0 表示未入睡；入睡后逐渐增加到 100；离开床后 100→109→0。");
        add("SpawnBlockPositionX", "重生点方块X", "玩家出生点下方方块的 X 坐标。");
        add("SpawnBlockPositionY", "重生点方块Y", "玩家出生点下方方块的 Y 坐标。");
        add("SpawnBlockPositionZ", "重生点方块Z", "玩家出生点下方方块的 Z 坐标。");
        add("SpawnDimension", "出生点维度", "玩家出生点所在维度：0 主世界、1 下界、2 末地。");
        add("SpawnX", "出生点X", "玩家出生点的 X 坐标。");
        add("SpawnY", "出生点Y", "玩家出生点的 Y 坐标。");
        add("SpawnZ", "出生点Z", "玩家出生点的 Z 坐标。");
        add("EnchantmentSeed", "附魔种子", "附魔台上准备附魔的附魔种子。");
        add("RideID", "坐骑ID", "玩家所骑乘实体的唯一ID。");
        add("LeftShoulderRiderID", "左肩乘客ID", "玩家左肩膀上实体的唯一ID。");
        add("RightShoulderRiderID", "右肩乘客ID", "玩家右肩膀上实体的唯一ID。");
        add("PlayerGameMode", "游戏模式", "玩家游戏模式：0 生存、1 创造、2 冒险、3 旁观。");
        add("PlayerLevel", "经验等级", "玩家经验条上的经验等级。");
        add("PlayerLevelProgress", "经验进度", "玩家经验条上的经验百分比（0–1）。");
        add("DimensionId", "维度ID", "玩家所处维度：0 主世界、1 下界、2 末地。");
        add("HasSeenCredits", "看过制作名单", "玩家已通过末地祭坛从末地回到主世界时为 true。");
        add("PlayerUIItems", "UI物品", "玩家 UI 上的物品（可能不存在）。");
        add("MapIndex", "地图索引", "未知。");
        add("Sneaking", "潜行", "玩家潜行时为 true。");
        add("HasDiedBefore", "曾死亡", "极限模式中死亡后为 true（默认不存在）。");
        add("AgentID", "智能体ID", "玩家所持智能体的唯一ID。");
        add("abilities", "玩家能力", "玩家权限 / 能力：build、mayfly、instabuild、flying、flySpeed 等。");

        // ---- 玩家能力 abilities ----
        add("attackmobs", "可攻击生物", "玩家是否能攻击生物。");
        add("attackplayers", "可攻击玩家", "玩家是否能攻击其他玩家。");
        add("build", "可放置方块", "玩家是否能放置方块。");
        add("doorsandswitches", "可开关门", "玩家是否能打开/关闭门、拉杆等方块。");
        add("flying", "正在飞行", "玩家是否处于飞行状态。");
        add("instabuild", "瞬间破坏", "玩家是否能瞬间破坏方块（创造模式）。");
        add("invulnerable", "无敌", "玩家是否无敌。");
        add("lightning", "可被闪电劈中", "玩家是否能被闪电劈中。");
        add("mayfly", "可飞行", "玩家是否被允许飞行。");
        add("mine", "可挖掘", "玩家是否能挖掘方块。");
        add("mute", "被禁言", "玩家是否被禁言。");
        add("noclip", "自由视角", "玩家是否拥有自由视角（穿墙飞行）。");
        add("op", "管理员权限", "玩家是否拥有管理员（OP）权限。");
        add("opencontainers", "可打开容器", "玩家是否能打开容器（箱子等）。");
        add("teleport", "可传送", "玩家是否能使用传送。");
        add("flySpeed", "飞行速度", "玩家的飞行速度。");
        add("walkSpeed", "移动速度", "玩家的移动速度。");
        add("verticalFlySpeed", "垂直飞行速度", "玩家的垂直飞行速度。");

        // ---- 方块实体共通（基岩版存档格式/方块实体格式）----
        add("BlockEntityVersion", "方块实体版本", "方块实体的数据版本，当前为 0。");
        add("id", "ID", "命名空间ID（方块实体为方块实体ID；物品附魔为魔咒ID；状态效果为效果ID，视上下文而定）。");
        add("x", "X坐标", "X 轴位置。");
        add("y", "Y坐标", "Y 轴位置。");
        add("z", "Z坐标", "Z 轴位置。");
        add("isMovable", "可被活塞移动", "已不再使用：方块实体可被活塞移动时为 true。");
        add("Items", "物品列表", "容器 / 物品栏内的物品列表（每项含 Slot 与物品堆叠字段）。");
        add("Slot", "槽位编号", "物品所在的槽位编号。");
        add("Count", "数量", "物品在单个槽位里的数量。");
        add("Damage", "元数据 / 损坏值", "物品栏字段 Damage 是元数据（数据值）；物品 tag 内的 Damage 是已消耗的耐久度（损坏值）。");
        add("Name", "名称", "名称（物品ID / 属性ID / 显示名称，视上下文而定）。");
        add("tag", "物品附加数据", "物品的附加 NBT 数据（display、ench、Damage 等）。");
        add("WasPickedUp", "是否被捡起过", "物品是否被玩家捡起过。");
        add("Block", "方块形式", "该物品的方块形式，在放置时使用。");
        add("display", "显示属性", "物品的显示属性（Name 显示名称、Lore 描述等）。");
        add("Lore", "描述文本", "显示为物品描述的字符串列表。");
        add("RepairCost", "修理惩罚", "使用铁砧修复、合并或重命名时，增加到基础等级成本中的经验等级数。");
        add("Unbreakable", "无法破坏", "为 1 时物品不会消耗耐久度。");
        add("ench", "附魔列表", "物品附有的魔咒列表（每项含 id 魔咒ID、lvl 等级）。");
        add("lvl", "魔咒等级", "魔咒的等级（1 起）。");
        add("customColor", "自定义颜色", "自定义 RGB 颜色（染色物品 / 皮革马铠 / 烟火之星等）。");
        add("Items", "物品列表", "容器内的物品列表。");
        add("LootTable", "战利品表", "用于在下次打开时填充物品栏的战利品表（可能不存在）。");
        add("LootTableSeed", "战利品表种子", "生成战利品表所需的种子号，0 表示随机。");
        add("Findable", "可被发现", "未知（箱子相关）。");
        add("forceunpair", "强制不合并", "箱子并排放置但不合并成大箱子时为 true（可能不存在）。");
        add("IsIgnoreShuffle", "忽略打乱", "未知（箱子相关）。");
        add("pairlead", "大箱子前部", "配对后形成的大箱子的前部（可能不存在）。");
        add("pairx", "配对X", "箱子的 X 轴配对位置（可能不存在）。");
        add("pairz", "配对Z", "箱子的 Z 轴配对位置（可能不存在）。");
        add("IsOpened", "已打开", "不再使用：箱子是否开启。");
        add("Base", "底色", "旗帜的底色（颜色编号）。");
        add("Type", "类型", "类型（旗帜：0 普通 / 1 不祥；物品：地图/书写等，视上下文）。");
        add("Patterns", "图案列表", "旗帜 / 盾牌的图案组合列表（Pattern 图案ID、Color 颜色）。");
        add("Pattern", "图案ID", "图案的 ID。");
        add("primary", "主要效果", "信标设定的主要效果（状态效果ID，0 表示未设定）。");
        add("secondary", "次要效果", "信标设定的次要效果（与主要效果相同则产生 II 级效果）。");
        add("color", "颜色", "床的被子颜色。");
        add("ShouldSpawnBees", "生成新蜜蜂", "蜂巢 / 蜂箱生成新蜜蜂时为 true。");
        add("Occupants", "蜂巢内实体", "蜂巢 / 蜂箱内的实体列表（TicksLeftToStay、ActorIdentifier、SaveData）。");
        add("TicksLeftToStay", "剩余停留刻数", "实体离开蜂巢 / 蜂箱前的游戏刻。");
        add("ActorIdentifier", "实体标识", "蜂巢 / 铜傀儡像内存储的单个实体（原版通常为 minecraft:bee<> 等）。");
        add("SaveData", "实体存档数据", "蜂巢 / 铜傀儡像等内部实体的 NBT 数据。");
        add("Direction", "敲响方向", "钟上次敲响方向：0 北、1 东、2 南、3 西、255 从未敲响。");
        add("Ringing", "正在敲响", "钟在敲响时为 true。");
        add("Ticks", "摆动刻数", "钟在敲响后持续摆动的游戏刻。");
        add("CookTime", "烹饪时间", "熔炉：已烹饪的刻数（200 刻=10 秒完成）；酿造台：完成酿造前的剩余刻数。");
        add("BurnTime", "剩余燃烧时间", "燃料在耗尽前的刻数。");
        add("BurnDuration", "燃料总燃烧时间", "使用的燃料允许的总燃烧刻数。");
        add("FuelAmount", "剩余燃料", "酿造台燃料的剩余量。");
        add("FuelTotal", "燃料总量", "酿造台燃料的最大值。");
        add("StoredXPInt", "储存经验", "熔炉储存的经验值数量。");
        add("TransferCooldown", "传输冷却", "漏斗下次物品传输的剩余时间（刻）；0–8 表示不会传送。");
        add("LastInteractedSlot", "最后交互槽位", "雕纹书架最后一个交互过的槽位（1–6，0 表示没有交互过）。");
        add("disabled_slots", "禁用槽位", "合成器被禁用的槽位位掩码：0x1 禁用 0 号槽，0x2 禁用 1 号槽，以此类推。");
        add("auto", "自动激活", "命令方块不需要红石而被激活时为 true。");
        add("conditionalMode", "条件制约模式", "命令方块处于条件制约模式下时为 true。");
        add("conditionMet", "条件已满足", "命令方块的条件是否满足（不受制约时为 true）。");
        add("LPCondionalMode", "条件选项开启", "命令方块条件选项是否开启。");
        add("LPRedstoneMode", "红石选项开启", "命令方块的红石激活选项是否开启。");
        add("LPCommandMode", "命令方块模式", "0 脉冲、1 循环、2 连锁。");
        add("powered", "已激活", "命令方块被红石激活时为 true。");
        add("Command", "命令", "命令方块内存储的命令字符串。");
        add("TickDelay", "延迟刻数", "命令方块执行前的延迟刻数。");
        add("ExecuteOnFirstTick", "首刻执行", "命令方块是否在第一个刻执行。");
        add("TrackOutput", "记录输出", "命令方块是否记录输出。");
        add("SuccessCount", "成功次数", "命令方块上次执行的成功次数。");
        add("LastOutput", "上次输出", "命令方块上次执行的输出信息。");
        add("LastOutputParams", "上次输出参数", "命令方块上次输出的参数列表。");
        add("OutputSignal", "输出信号", "红石比较器的模拟信号输出强度。");
        add("Active", "已激活", "潮涌核心被激活时为 true。");
        add("Target", "目标ID", "潮涌核心正在攻击 / 其他实体锁定的实体唯一ID；无目标时为 -1。");
        add("Pose", "姿势", "铜傀儡像的姿势：0 站立、1 坐下、2 奔跑、3 大字。");
        add("Actor", "内部实体", "铜傀儡像等内部存储的实体数据。");
        add("Cooldown", "冷却刻数", "嘎枝之心周期检查的冷却游戏刻。");
        add("SpawnedCreakingID", "嘎枝ID", "生成的嘎枝的唯一ID（可能不存在）。");
        add("animation", "播放动画", "饰纹陶罐装填物品后播放动画时为 true。");
        add("item", "物品", "存储的物品（物品堆叠）。");
        add("sherds", "陶片列表", "饰纹陶罐各面的陶片样式（后、左、右、前共 4 个，命名空间ID）。");
        add("rott", "书本旋转角", "附魔台上的书本的旋转角度。");
        add("Age", "年龄", "末地折跃门的年龄（刻），超过 200 时不会产生光柱。");
        add("EndGatewayBadPosChecked", "已检查传送点", "可能表示是否检查过 ExitPortal 所指坐标是否符合条件。");
        add("ExitPortal", "传送目标", "实体进入折跃门后传送的地点坐标 [X, Y, Z]。");
        add("PlantBlock", "花盆内方块", "花盆内展示的方块数据。");
        add("ItemDropChance", "掉落概率", "物品展示框被破坏后掉落所展示物品的概率（可能不存在）。");
        add("ItemRotation", "物品旋转角", "物品展示框中所展示物品的旋转角度（可能不存在）。");
        add("Item", "物品", "展示框 / 讲台等存储的物品堆叠。");
        add("final_state", "最终状态", "拼图方块将变成的方块（命名空间ID）。");
        add("joint", "连接类型", "拼图方块的连接类型：rollable 或 aligned。");
        add("target_pool", "目标池", "拼图方块的目标池，用于从中选择结构。");
        add("target", "目标名称", "拼图方块的目标名称，用于与其他结构中同名目标对齐。");
        add("name", "名称", "拼图方块的名称，用于与其他结构中目标标签同名者对齐。");
        add("RecordItem", "唱片物品", "唱片机装载的音乐唱片（物品堆叠，可能不存在）。");
        add("book", "书本", "讲台上的具体物品（物品堆叠，可能不存在）。");
        add("hasBook", "有书本", "讲台放置书本后为 true（可能不存在）。");
        add("page", "当前页码", "书本目前的页码（可能不存在）。");
        add("totalPages", "总页数", "书本的总页码数（可能不存在）。");
        add("movingBlock", "移动的方块", "被活塞移动的方块数据。");
        add("movingBlockExtra", "移动方块额外值", "被移动方块的充水等额外值。");
        add("movingEntity", "移动方块实体", "该移动方块储存的方块实体数据。");
        add("pistonPosX", "活塞X", "活塞基底的 X 轴坐标。");
        add("pistonPosY", "活塞Y", "活塞基底的 Y 轴坐标。");
        add("pistonPosZ", "活塞Z", "活塞基底的 Z 轴坐标。");
        add("AttachedBlocks", "附着方块", "活塞需要移动的方块坐标列表 [X,Y,Z, X,Y,Z, ...]。");
        add("BreakBlocks", "破坏方块", "活塞需要破坏（而不能正常移动）的方块坐标列表。");
        add("LastProgress", "上一刻移动距离", "方块在 1 个游戏刻前被移动的距离。");
        add("Progress", "进度", "方块 / 反应核进度（活塞：移动距离 0.0/0.5/1.0；下界反应核：运作刻数）。");
        add("State", "状态", "活塞当前状态：0 未伸出、1 不完全伸出、2 完全伸出、3 不完全收回。");
        add("NewState", "新状态", "活塞将要成为的状态。");
        add("Sticky", "黏性活塞", "为黏性活塞时为 true。");
        add("cursors", "蔓延信号列表", "幽匿催发体储存蔓延信号的列表（charge、decay、facing、update、x/y/z）。");
        add("charge", "能量", "信号拥有的能量。");
        add("decay", "衰减标记", "信号经过幽匿块/脉络后为 1（可自由蔓延），否则为 0。");
        add("facing", "朝向", "朝向（潜影盒：0 下、1 上、2 北、3 南、4 西、5 东）。");
        add("update", "蔓延倒计时", "距离下一次蔓延的时间（刻）。");
        add("VibrationListener", "振动监听器", "幽匿尖啸体 / 感测体的振动监听数据。");
        add("event", "监听事件", "振动监听器上一次监听的游戏事件（数字ID）。");
        add("pending", "待处理振动", "本次监听的振动数据（distance、projectile、source、vibration、x/y/z）。");
        add("distance", "距离", "振动源距振动接收者的距离。");
        add("projectile", "弹射物ID", "若振动由弹射物引起，则为抛出该弹射物的实体唯一ID。");
        add("source", "来源实体ID", "若振动由实体引起，则为引起该振动的实体唯一ID。");
        add("vibration", "振动事件", "产生此振动的游戏事件ID。");
        add("selector", "选择器", "振动选择器的数据。");
        add("context", "候选振动", "候选的振动数据（结构与 pending 相同）。");
        add("tick", "刻数", "未知（振动选择器相关）。");
        add("FrontText", "正面文本", "告示牌正面携带的数据（Text、SignTextColor 等）。");
        add("BackText", "背面文本", "告示牌背面携带的数据（结构与 FrontText 相同）。");
        add("Text", "文本", "告示牌上显示的文字信息。");
        add("TextOwner", "文本编辑者ID", "最后一次编辑告示牌文本的玩家唯一ID。");
        add("SignTextColor", "文字颜色", "告示牌文字颜色（32 位小端序 RGBA 整数）。");
        add("IgnoreLighting", "文字发光", "告示牌该面文字发光（或使用荧光墨囊）时为 true。");
        add("HideGlowOutline", "隐藏发光轮廓", "告示牌该面文字发光时不显示外框轮廓时为 true。");
        add("PersistFormatting", "保留格式", "未知（告示牌相关，默认 1）。");
        add("IsWaxed", "已涂蜡", "告示牌是否使用蜜脾涂蜡。");
        add("DoingAnimation", "播放动画", "头颅是否正在播放动画（如猪灵头颅扇耳、龙首张嘴）。");
        add("MouthTickCount", "动画刻数", "头颅播放动画的总游戏刻数。");
        add("SkullType", "头颅类型", "头颅类型（1.21.40 拆分方块ID后固定为 -1）。");
        add("animationMode", "动画模式", "结构方块动画模式：0 无、1 按层放置、2 按方块放置。");
        add("animationSeconds", "动画时长", "结构加载动画的持续时间（秒）。");
        add("data", "数据", "结构方块模式：0 数据、1 保存、2 加载、3 角落、5 3D导出；其他上下文中为数据值。");
        add("dataField", "数据字段", "未知（结构方块）。");
        add("ignoreEntities", "忽略实体", "结构内的实体是否被忽略。");
        add("includePlayers", "包含玩家", "结构内的玩家是否显示（但不保存玩家实体，可能不存在）。");
        add("integrity", "完整度", "放置结构的完整度（0–1）。");
        add("isPowered", "已激活", "结构方块被红石激活时为 true。");
        add("lastTouchedPlayerId", "最后操作玩家ID", "上次使用结构方块的玩家唯一ID。");
        add("mirror", "镜像", "结构镜像：0 不镜像、1 X轴、2 Z轴、3 XZ均镜像。");
        add("redstoneSaveMode", "红石保存模式", "结构方块保存模式：0 内存、1 硬盘。");
        add("removeBlocks", "移除方块", "结构内的方块是否被忽略。");
        add("rotation", "旋转角度", "结构旋转：0 不旋转、1 90°、2 180°、3 270°（头颅/其他上下文为旋转角）。");
        add("seed", "种子", "用于结构完整性的种子，0 表示随机。");
        add("showBoundingBox", "显示边界框", "结构方块为创造模式玩家展示边界框时为 true。");
        add("structureName", "结构名称", "结构的名称。");
        add("xStructureOffset", "结构X偏移", "结构的 X 轴偏移量。");
        add("xStructureSize", "结构X大小", "结构的 X 轴大小。");
        add("yStructureOffset", "结构Y偏移", "结构的 Y 轴偏移量。");
        add("yStructureSize", "结构Y大小", "结构的 Y 轴大小。");
        add("zStructureOffset", "结构Z偏移", "结构的 Z 轴偏移量。");
        add("zStructureSize", "结构Z大小", "结构的 Z 轴大小。");
        add("brush_count", "刷扫次数", "可疑的沙子 / 沙砾被刷扫的次数。");
        add("brush_direction", "清刷方向", "清刷方向：1–6 对应下、上、北、南、西、东。");
        add("cooldown_end_at", "冷却结束时间", "试炼刷怪笼冷却的结束时间（不存在时默认 0）。");
        add("current_mobs", "当前生物", "试炼刷怪笼当前存活的生物 UUID 列表。");
        add("uuid", "UUID", "UUID（64 位整数）。");
        add("next_mob_spawns_at", "下次生成时间", "试炼刷怪笼下一次生物生成的最早时间。");
        add("normal_config", "普通配置", "试炼刷怪笼普通变种的配置（旧字段或结构路径）。");
        add("ominous_config", "不祥配置", "试炼刷怪笼不祥变种的配置（旧字段或结构路径）。");
        add("registered_players", "已加入玩家", "加入试炼的玩家 UUID 列表。");
        add("required_player_range", "检测玩家范围", "检测加入试炼玩家的范围（1–128，默认 14）。");
        add("spawn_data", "下次生成数据", "试炼刷怪笼下一次生成生物的数据。");
        add("selected_loot_table", "正在喷出物品", "正在喷出物品的战利品表。");
        add("total_mobs_spawned", "生成生物总数", "试炼刷怪笼生成的生物总数。");
        add("config", "配置", "宝库的配置数据。");
        add("key_item", "解锁物品", "解锁宝库所需的物品（物品堆叠）。");
        add("display_item", "展示物品", "宝库内渲染的物品（物品堆叠）。");
        add("items_to_eject", "喷出奖励", "宝库将要喷出的奖励物品列表。");
        add("rewarded_players", "已领奖玩家", "已经接受宝库奖励的玩家 UUID 列表。");
        add("Cooldown", "冷却刻数", "周期检查的冷却游戏刻。");
        add("note", "音高", "音符盒的音高（0–24）。");
        add("HasFinished", "已结束", "下界反应核运作结束后为 true（并变成黑色纹理）。");
        add("IsInitialized", "已初始化", "下界反应核被激活后为 true（并变成红色纹理）。");

        // ---- 物品共通（基岩版存档格式/物品格式）----
        add("CanDestroy", "可破坏方块", "冒险模式下该物品能破坏的方块ID列表（可能不存在）。");
        add("CanPlaceOn", "可放置于", "冒险模式下该方块可放置于其上的方块ID列表（可能不存在）。");
        add("minecraft:item_lock", "物品锁定", "锁定物品在物品栏内：1=锁定在槽位无法取出，2=锁定在物品栏。");
        add("minecraft:keep_on_death", "死亡保留", "1 表示死亡后不会掉落。");
        add("pages", "书页列表", "书 / 书与笔的页码列表（每页含 text 文本、photoname 图片名）。");
        add("text", "文本", "书页的文本内容。");
        add("photoname", "图片名", "书页上的图片名称。");
        add("author", "作者", "书的作者。");
        add("title", "标题", "书的标题。");
        add("xuid", "书ID", "书的 ID（64 位整数）。");
        add("generation", "副本等级", "书的副本等级：0 原版、1 复制、2 复制之复制、3 破烂不堪。");
        add("Fireworks", "烟花效果", "烟花火箭的效果数据（Explosions 爆裂列表、Flight 飞行时间）。");
        add("Explosions", "爆裂列表", "烟花火箭的爆裂组合列表。");
        add("Flight", "飞行时间", "烟花的飞行时间（等于合成所用火药数量，-128–127）。");
        add("FireworksItem", "爆裂效果", "烟火之星提供的爆裂效果。");
        add("chargedItem", "装填物品", "弩所装填的物品堆叠。");
        add("wasJustBrewed", "刚酿造", "药水通过酿造获得时为 true（可能不存在）。");
        add("Trim", "盔甲纹饰", "盔甲纹饰属性（Material 材料、Pattern 图案）。");
        add("Material", "纹饰材料", "盔甲纹饰的材料。");
        add("map_is_init", "初始地图", "是否为创建世界时提供的初始地图。");
        add("map_uuid", "地图UUID", "地图的 UUID。");
        add("map_name_index", "地图名称索引", "地图名称的索引。");
        add("map_display_players", "显示玩家标记", "地图是否显示玩家标记（可能不存在）。");
        add("map_scale", "地图缩放等级", "地图缩放等级（0–3）。");
        add("map_is_scaling", "正在缩放", "地图是否经过缩放处理。");
        add("active_time", "发光剩余时间", "荧光棒激活后的剩余发光时间。");
        add("AppendCustomName", "使用实体名称", "实体颜色、状态和ID是否用于生成桶物品名称，默认 true。");
        add("ColorID", "颜色本地化键", "颜色的本地化键名，用于生成桶的名称。");
        add("Color2ID", "第二颜色键", "第二种颜色的本地化键名。");
        add("BodyID", "状态本地化键", "桶内实体的状态，用于生成桶的名称。");
        add("GroupName", "组名", "未知（用于生成桶的名称）。");
        add("trackingHandle", "追踪ID", "磁石 / 磁石指针所跟踪的磁石唯一ID。");
        add("storage_item_component_content", "容器内容", "收纳袋等储存物品组件所引用容器的内容（Items、bundle_weight）。");
        add("bundle_weight", "内容权重", "保存时计算得到的容器内容总权重。");

        return m;
    }();
    auto it = kMap.find(key);
    return it == kMap.end() ? nullptr : &it->second;
}

bool isItemContainerKey(std::string_view k) {
    static constexpr std::array<std::string_view, 24> kKeys = {
        "Items", "Inventory", "EnderChestInventory", "PlayerUIItems", "Offhand", "Mainhand", "Armor", "ItemInHand",
        "Item", "item", "book", "RecordItem", "chargedItem", "buyA", "buyB", "sell", "key_item", "display_item",
        "Item1", "Item2", "Item3", "Item4", "storage_item_component_content", "Attack"
    };
    for (auto x : kKeys) {
        if (x == k) return true;
    }
    return false;
}

bool isItemRootKey(std::string_view k) {
    // 这些键的子标签直接是“物品堆叠”字段（Name/Count/Damage/tag/Block...）
    static constexpr std::array<std::string_view, 22> kKeys = {
        "Inventory", "EnderChestInventory", "PlayerUIItems", "Offhand", "Mainhand", "Armor", "ItemInHand",
        "Item", "item", "book", "RecordItem", "chargedItem", "buyA", "buyB", "sell", "key_item", "display_item",
        "Item1", "Item2", "Item3", "Item4", "storage_item_component_content"
    };
    for (auto x : kKeys) {
        if (x == k) return true;
    }
    return false;
}

Info lookupAbility(std::string_view name) {
    if (auto const* b = findBase(name)) {
        static std::array<std::string_view, 19> const kAbilityKeys = {
            "attackmobs", "attackplayers", "build", "doorsandswitches", "flying", "instabuild", "invulnerable",
            "lightning", "mayfly", "mine", "mute", "noclip", "op", "opencontainers", "teleport", "flySpeed",
            "walkSpeed", "verticalFlySpeed", "build"
        };
        for (auto k : kAbilityKeys) {
            if (k == name) return *b;
        }
    }
    return {};
}

Info lookupItem(std::string_view name, Segs const& segs, std::string_view parent, NodeKind kind) {
    bool const inTag = hasSeg(segs, "tag");
    bool const inDisplay = hasSeg(segs, "display");
    bool const inEnch = hasSeg(segs, "ench");
    bool const inFireworks = hasSeg(segs, "Fireworks") || hasSeg(segs, "FireworksItem");
    if (name == "Name") {
        if (inDisplay) {
            return {"显示名称", "物品在提示框 / 物品栏中显示的自定义名称（JSON 文本组件）。"};
        }
        if (inEnch) return {"魔咒名称", "魔咒的名称（旧版 / 部分上下文）。"};
        return {"物品ID", "物品的命名空间ID（如 minecraft:diamond_sword）。"};
    }
    if (name == "id") {
        if (inEnch) return {"魔咒ID", "魔咒的数字ID（参见基岩版数据值/魔咒ID）。"};
        return findBase("id") ? *findBase("id") : Info{};
    }
    if (name == "Damage") {
        if (inTag) return {"损坏值", "物品已消耗的耐久度（0 = 全新，数值越大越接近损坏）。注意：物品栏字段 Damage 是元数据，不是损坏值；这里的 tag/Damage 才是损坏值。"};
        return {"元数据", "物品的数据值 / 元数据（用于区分变种等），不是耐久损坏值；损坏值在 tag 内的 Damage。"};
    }
    if (name == "Count") return {"数量", "物品在单个槽位里的数量。"};
    if (name == "Slot") return {"槽位编号", "物品所在的槽位编号（如箱子 0–26、玩家物品栏 0–35 等）。"};
    if (name == "tag") return {"物品附加数据", "物品的附加 NBT 数据（display、ench、Damage、Unbreakable 等）。"};
    if (name == "Block") return {"方块形式", "该物品的方块形式，在放置时使用。"};
    if (name == "WasPickedUp") return {"是否被捡起过", "物品是否被玩家捡起过。"};
    if (name == "display") return {"显示属性", "物品的显示属性：Name 显示名称、Lore 描述文本等。"};
    if (name == "Lore") return {"描述文本", "显示为物品描述的字符串列表。"};
    if (name == "RepairCost") return {"修理惩罚", "使用铁砧修复、合并或重命名时，增加到基础等级成本中的经验等级数。"};
    if (name == "Unbreakable") return {"无法破坏", "为 1 时物品不会消耗耐久度（不显示提示框文字）。Ctrl + 双击物品栏 tag 提示词可快速添加。"};
    if (name == "ench") return {"附魔列表", "物品附有的魔咒列表（每项含 id 魔咒ID、lvl 等级）。"};
    if (name == "lvl") return {"魔咒等级", "魔咒的等级（1 起）。"};
    if (name == "customColor") return {"自定义颜色", "自定义 RGB 颜色（染色物品 / 皮革马铠 / 烟火之星等）。"};
    if (name == "CanDestroy") return {"可破坏方块", "冒险模式下该物品能破坏的方块ID列表（可能不存在）。"};
    if (name == "CanPlaceOn") return {"可放置于", "冒险模式下该方块可放置于其上的方块ID列表（可能不存在）。"};
    if (name == "minecraft:item_lock") return {"物品锁定", "锁定物品在物品栏内：1=锁定在槽位无法取出，2=锁定在物品栏。"};
    if (name == "minecraft:keep_on_death") return {"死亡保留", "1 表示死亡后不会掉落。"};
    if (name == "pages") return {"书页列表", "书 / 书与笔的页码列表（每页含 text 文本、photoname 图片名）。"};
    if (name == "text") return {"文本", "书页的文本内容。"};
    if (name == "photoname") return {"图片名", "书页上的图片名称。"};
    if (name == "author") return {"作者", "书的作者。"};
    if (name == "title") return {"标题", "书的标题。"};
    if (name == "xuid") return {"书ID", "书的 ID（64 位整数）。"};
    if (name == "generation") return {"副本等级", "书的副本等级：0 原版、1 复制、2 复制之复制、3 破烂不堪。"};
    if (name == "Fireworks") return {"烟花效果", "烟花火箭的效果数据（Explosions 爆裂列表、Flight 飞行时间）。"};
    if (name == "Explosions") return {"爆裂列表", "烟花火箭的爆裂组合列表。"};
    if (name == "Flight") return {"飞行时间", "烟花的飞行时间（等于合成所用火药数量）。"};
    if (name == "FireworksItem") return {"爆裂效果", "烟火之星提供的爆裂效果。"};
    if (name == "chargedItem") return {"装填物品", "弩所装填的物品堆叠。"};
    if (name == "wasJustBrewed") return {"刚酿造", "药水通过酿造获得时为 true（可能不存在）。"};
    if (name == "Trim") return {"盔甲纹饰", "盔甲纹饰属性（Material 材料、Pattern 图案）。"};
    if (name == "Material") return {"纹饰材料", "盔甲纹饰的材料。"};
    if (name == "Pattern") return {"纹饰图案", "盔甲纹饰的图案（物品上下文）；或旗帜图案ID。"};
    if (name == "AppendCustomName") return {"使用实体名称", "实体颜色、状态和ID是否用于生成桶物品名称，默认 true。"};
    if (name == "CustomName") return {"自定义名称", "桶内实体的自定义名称（用于生成桶的名称，可能不存在）。"};
    if (name == "ColorID") return {"颜色本地化键", "颜色的本地化键名，用于生成桶的名称。"};
    if (name == "Color2ID") return {"第二颜色键", "第二种颜色的本地化键名。"};
    if (name == "BodyID") return {"状态本地化键", "桶内实体的状态，用于生成桶的名称。"};
    if (name == "GroupName") return {"组名", "未知（用于生成桶的名称）。"};
    if (name == "storage_item_component_content") return {"容器内容", "收纳袋等储存物品组件所引用容器的内容（Items、bundle_weight）。"};
    if (name == "bundle_weight") return {"内容权重", "保存时计算得到的容器内容总权重。"};
    if (inFireworks && name == "Explosions") return {"爆裂列表", "烟花火箭的爆裂组合列表。"};
    (void)parent;
    (void)kind;
    return {};
}

Info lookupListElement(std::string_view parent, std::string_view grand, int index, NodeKind kind) {
    auto axis3 = [&](char const* a, char const* b, char const* c, char const* detail) -> Info {
        if (index == 0) return {a, detail};
        if (index == 1) return {b, detail};
        if (index == 2) return {c, detail};
        return {};
    };
    if (parent == "Pos") {
        return axis3("X坐标", "Y坐标", "Z坐标", "实体位置的 X/Y/Z 分量（单位方块）。");
    }
    if (parent == "Motion") {
        return axis3("速度dX", "速度dY", "速度dZ", "实体速度的 dX/dY/dZ 分量（单位米/刻）。");
    }
    if (parent == "Rotation") {
        if (index == 0) return {"偏航", "实体绕 Y 轴顺时针旋转的朝向角：正南为 0，不超过 360 度。"};
        if (index == 1) return {"俯仰", "实体与地平线的偏角：水平为 0，向下看为正值，不超过 ±90 度。"};
        return {};
    }
    if (parent == "ExitPortal") return axis3("目标X", "目标Y", "目标Z", "末地折跃门传送目标的 X/Y/Z 坐标。");
    if (parent == "AttachedBlocks" || parent == "BreakBlocks") {
        int const m = index >= 0 ? index % 3 : -1;
        if (m == 0) return {"方块X", "坐标列表中的 X 分量。"};
        if (m == 1) return {"方块Y", "坐标列表中的 Y 分量。"};
        if (m == 2) return {"方块Z", "坐标列表中的 Z 分量。"};
        return {};
    }
    if (parent == "Inventory" || parent == "EnderChestInventory" || parent == "Items" || parent == "PlayerUIItems"
        || parent == "Offhand" || parent == "Mainhand" || parent == "Armor" || parent == "ItemInHand"
        || parent == "storage_item_component_content") {
        return {"物品堆叠", "物品条目：通常含 Slot 槽位、Name 物品ID、Count 数量、Damage 元数据、tag 附加数据等。"};
    }
    if (parent == "ActiveEffects") {
        return {"状态效果", "状态效果条目：Id 效果ID、Amplifier 等级、Duration 剩余刻数、Ambient 环境效果、ShowParticles 粒子。"};
    }
    if (parent == "Attributes") {
        return {"属性条目", "属性条目：Name 属性ID、Current 当前值、Max 最大值、Min 最小值、DefaultMax/DefaultMin 默认值。"};
    }
    if (parent == "Modifiers") {
        return {"属性修饰符", "属性修饰符：Name 名称、Amount 数值、Operation 运算、Operand 操作数等。"};
    }
    if (parent == "Offers" || parent == "Recipes") {
        return {"交易条目", "交易配方：buyA 购买物品A、buyB 购买物品B、sell 出售物品、maxUses 最大次数、uses 已用次数等。"};
    }
    if (parent == "LinksTag" || parent == "Links") {
        return {"连接条目", "实体连接：entityID 目标实体唯一ID、LinkID 连接ID。"};
    }
    if (parent == "Patterns") {
        return {"旗帜图案", "旗帜/盾牌图案：Pattern 图案ID、Color 颜色编号。"};
    }
    if (parent == "Tags") return {"记分板标签", "实体的记分板标签（字符串）。"};
    if (parent == "definitions") return {"定义条目", "实体定义组件群的条目（字符串）。"};
    if (parent == "pages") return {"书页", "书的一页：text 文本内容、photoname 图片名称。"};
    if (parent == "Explosions") return {"爆裂效果", "烟花火箭的一个爆裂效果条目。"};
    if (parent == "sherds") return {"陶片", "饰纹陶罐某面的陶片命名空间ID。"};
    if (parent == "cursors") return {"蔓延信号", "幽匿催发体蔓延信号：charge 能量、decay 衰减、facing 朝向、update 倒计时、x/y/z 坐标。"};
    if (parent == "Occupants") return {"蜂巢内实体", "蜂巢/蜂箱内实体：TicksLeftToStay 剩余刻数、ActorIdentifier 标识、SaveData 存档数据。"};
    if (parent == "current_mobs" || parent == "registered_players" || parent == "rewarded_players") {
        return {"UUID条目", "实体/玩家的 UUID 条目（含 uuid 字段）。"};
    }
    if (parent == "items_to_eject" || parent == "spawn_potentials" || parent == "loot_tables_to_eject") {
        return {"生成/奖励条目", "生成或奖励条目（weight 权重、data 数据等）。"};
    }
    if (parent == "AttachedBlocks" || parent == "BreakBlocks" || parent == "ExitPortal") return {};
    (void)grand;
    (void)kind;
    return {};
}

} // namespace

Info lookup(std::string_view path, std::string_view name, NodeKind kind) {
    if (name.empty()) return {};

    Segs const segs = splitPath(path);
    bool const listElem = !name.empty() && name[0] == '#';
    std::string_view const parent = segs.size() >= 2 ? segs[segs.size() - 2] : std::string_view{};
    std::string_view const grand  = segs.size() >= 3 ? segs[segs.size() - 3] : std::string_view{};

    if (listElem) {
        int const idx = segs.empty() ? -1 : parseIdx(segs.back());
        return lookupListElement(parent, grand, idx, kind);
    }

    // 玩家 abilities 子字段（abilities 本身在基础表）
    if (hasSegExceptLast(segs, "abilities")) {
        Info a = lookupAbility(name);
        if (a.shortZh) return a;
    }

    // 属性 Attributes / 修饰符
    if (hasSeg(segs, "Attributes")) {
        if (parent == "Modifiers" || hasSegExceptLast(segs, "Modifiers")) {
            if (name == "Name") return {"修饰符名称", "属性修饰符的名称。"};
            if (name == "Amount") return {"修饰符数值", "属性修饰符的数值。"};
            if (name == "Operation") return {"运算方式", "属性修饰符的运算方式（0 加算、1 乘算、2 最终乘算等）。"};
            if (name == "Operand") return {"操作数", "属性修饰符的操作数。"};
            if (name == "UUID") return {"修饰符UUID", "属性修饰符的 UUID。"};
            return {};
        }
        if (name == "Name") return {"属性ID", "属性命名空间ID（如 minecraft:health、minecraft:movement）。"};
        if (name == "Current") return {"当前值", "属性的当前数值。"};
        if (name == "Max") return {"最大值", "属性的当前最大值。"};
        if (name == "Min") return {"最小值", "属性的当前最小值。"};
        if (name == "DefaultMax") return {"默认最大值", "属性的默认最大值。"};
        if (name == "DefaultMin") return {"默认最小值", "属性的默认最小值。"};
        if (name == "Modifiers") return {"修饰符列表", "属性修饰符列表（Name、Amount、Operation、Operand 等）。"};
    }

    // 状态效果 ActiveEffects
    if (hasSeg(segs, "ActiveEffects")) {
        if (name == "Id" || name == "id") return {"效果ID", "状态效果的数字ID（参见基岩版数据值/状态效果ID）。"};
        if (name == "Amplifier") return {"效果等级", "状态效果的等级（0 表示 I 级，1 表示 II 级，以此类推）。"};
        if (name == "Duration") return {"持续时间", "状态效果的剩余持续时间（刻）；-1 表示无限。"};
        if (name == "Ambient") return {"环境效果", "是否由信标等环境来源提供（仅影响显示）。"};
        if (name == "ShowParticles") return {"显示粒子", "是否显示状态效果粒子。"};
        if (name == "DisplayOnHUD") return {"HUD显示", "是否在界面上显示该效果。"};
    }

    // 村民交易 Offers/Recipes
    if (hasSeg(segs, "Offers") || hasSeg(segs, "Recipes")) {
        if (name == "buyA") return {"购买物品A", "玩家需要支付的第一种物品（物品堆叠）。"};
        if (name == "buyB") return {"购买物品B", "玩家需要支付的第二种物品（物品堆叠，可不存在）。"};
        if (name == "sell") return {"出售物品", "交易获得的物品（物品堆叠）。"};
        if (name == "maxUses") return {"最大交易次数", "该交易可被使用的最大次数。"};
        if (name == "uses") return {"已用次数", "该交易已被使用的次数。"};
        if (name == "rewardExp") return {"奖励经验", "交易是否给予经验。"};
        if (name == "priceMultiplierA") return {"价格倍率A", "购买物品A 的价格倍率。"};
        if (name == "priceMultiplierB") return {"价格倍率B", "购买物品B 的价格倍率。"};
        if (name == "traderExp") return {"交易经验", "该交易给予村民的交易经验。"};
        if (name == "tier") return {"交易等级", "该交易解锁所需的村民交易等级。"};
        if (name == "demand") return {"需求值", "该交易的需求值（影响价格）。"};
        if (name == "quantity") return {"数量", "交易数量（部分上下文）。"};
    }

    // 连接 LinksTag/Links
    if (hasSeg(segs, "LinksTag") || hasSeg(segs, "Links")) {
        if (name == "entityID") return {"实体ID", "连接目标实体的唯一ID。"};
        if (name == "LinkID") return {"连接ID", "连接类型 / 编号。"};
    }

    // 旗帜图案
    if (parent == "Patterns" || hasSeg(segs, "Patterns")) {
        if (name == "Pattern") return {"图案ID", "旗帜图案的 ID（参见旗帜/方块实体）。"};
        if (name == "Color") return {"图案颜色", "旗帜图案的颜色编号。"};
    }

    // 告示牌 FrontText/BackText
    if (hasSeg(segs, "FrontText") || hasSeg(segs, "BackText")) {
        if (name == "Text") return {"文本", "告示牌该面显示的文字。"};
        if (name == "TextOwner") return {"文本编辑者ID", "最后一次编辑该面文本的玩家唯一ID。"};
        if (name == "SignTextColor") return {"文字颜色", "告示牌文字颜色（32 位小端序 RGBA 整数）。"};
        if (name == "IgnoreLighting") return {"文字发光", "该面文字发光（或使用荧光墨囊）时为 true。"};
        if (name == "HideGlowOutline") return {"隐藏发光轮廓", "该面文字发光时不显示外框轮廓时为 true。"};
        if (name == "PersistFormatting") return {"保留格式", "未知（告示牌相关，默认 1）。"};
    }

    // 物品上下文（祖先包含物品列表键或位于 tag/display 下）
    bool const inItem = hasSeg(segs, "Items") || hasSeg(segs, "Inventory") || hasSeg(segs, "EnderChestInventory")
                     || hasSeg(segs, "PlayerUIItems") || hasSeg(segs, "Offhand") || hasSeg(segs, "Mainhand")
                     || hasSeg(segs, "Armor") || hasSeg(segs, "ItemInHand") || hasSeg(segs, "Item")
                     || hasSeg(segs, "item") || hasSeg(segs, "book") || hasSeg(segs, "RecordItem")
                     || hasSeg(segs, "chargedItem") || hasSeg(segs, "buyA") || hasSeg(segs, "buyB")
                     || hasSeg(segs, "sell") || hasSeg(segs, "key_item") || hasSeg(segs, "display_item")
                     || hasSeg(segs, "storage_item_component_content") || hasSeg(segs, "display")
                     || hasSeg(segs, "ench") || (parent == "tag");
    if (inItem) {
        Info i = lookupItem(name, segs, parent, kind);
        if (i.shortZh) return i;
    }

    // 上下文歧义键
    if (name == "Rotation") {
        if (kind == NodeKind::List) {
            return {"朝向", "实体朝向 [偏航, 俯仰]：偏航绕Y轴顺时针（正南=0）；俯仰水平0、向下为正（±90°）。"};
        }
        if (hasSeg(segs, "FrontText") || hasSeg(segs, "BackText")) return {"旋转角", "旋转角度。"};
        return {"旋转角", "头颅/其他方块实体的旋转角度（0 朝北，正值为顺时针）。"};
    }
    if (name == "Color") {
        if (parent == "Patterns") return {"图案颜色", "旗帜图案的颜色编号。"};
        if (hasSeg(segs, "display") || hasSeg(segs, "Trim")) return {"颜色", "颜色值。"};
        return {"颜色", "实体品种 / 颜色（猫、马、热带鱼等使用），默认 0。"};
    }
    if (name == "Type") {
        if (hasSeg(segs, "FrontText") || hasSeg(segs, "BackText")) return {"类型", "类型。"};
        if (parent == "Patterns") return {"类型", "类型。"};
        return {"类型", "类型 / 种类（旗帜：0 普通、1 不祥；物品：地图/书写等，视上下文而定）。"};
    }
    if (name == "id") {
        if (hasSeg(segs, "ench")) return {"魔咒ID", "魔咒的数字ID（参见基岩版数据值/魔咒ID）。"};
        if (hasSeg(segs, "ActiveEffects")) return {"效果ID", "状态效果的数字ID。"};
        if (segs.size() == 1) return {"方块实体ID", "方块实体的命名空间ID（如 minecraft:chest、minecraft:command_block）。"};
        if (auto const* b = findBase("id")) return *b;
    }

    if (auto const* b = findBase(name)) return *b;
    return {};
}

} // namespace bedieditor::nbtzh
