# 3D 模型方块 / 缺失物品渲染图（v1.9.2 新增）

用于替代等轴测合成在「3D 模型方块」（铁砧 / 砂轮 / 附魔台 / 酿造台 / 箱子 等）上的失真，并补齐部分缺失贴图的物品（旗帜 / 盾牌 / 调试棒 / 钻石鹦鹉螺盔甲 / 木长矛）。
- 位置：`assets/renders/<stem>.png`；映射：`src/ui/RenderImages.inc`（83 条 ID → 69 张 PNG）
- 来源：Minecraft Wiki 方块/物品渲染图（中文 `zh.minecraft.wiki` / 英文 `minecraft.wiki`）；许可 **CC BY-NC-SA 3.0**（署名 / 非商业 / 相同方式共享）。
- 处理：取页面首图（GIF 取首帧）、裁掉全透明边、等比缩放至最长边 ≤160 px、转 PNG；未修改图像内容。
- 同图复用：`chipped_anvil` / `damaged_anvil` → `anvil`；`lit_furnace` → `furnace`；各氧化/涂蜡 `*_copper_golem_statue` → `copper_golem_statue`；`*_repeater` / `*_comparator` → `repeater` / `comparator`。
- 使用：优先于等轴测合成（若游戏资源包有对应物品贴图仍优先用官方贴图）；未收录的方块仍走等轴测合成（52×60 真等轴测比例）。

| stem | Wiki 页面 | 语言 | 源文件 | 用于（Bedrock ID） |
|---|---|---|---|---|
| `anvil.png` | 铁砧 | 中文 Wiki | `Anvil_(N)_JE3.png` | `anvil`, `chipped_anvil`, `damaged_anvil` |
| `banner.png` | 旗帜 | 中文 Wiki | `Animated_white_banner.gif` | `banner` |
| `beacon.png` | 信标 | 中文 Wiki | `Beacon_JE6.png` | `beacon` |
| `bell.png` | 钟 | 中文 Wiki | `Bell_JE4_BE3.png` | `bell` |
| `blast_furnace.png` | 高炉 | 中文 Wiki | `Blast_Furnace_(S)_JE1.png` | `blast_furnace` |
| `bookshelf.png` | 书架 | 中文 Wiki | `Bookshelf_JE4_BE2.png` | `bookshelf` |
| `brewing_stand.png` | 酿造台 | 中文 Wiki | `Brewing_Stand_JE4_BE3.png` | `brewing_stand` |
| `calibrated_sculk_sensor.png` | 校频幽匿感测体 | 中文 Wiki | `Inactive_Calibrated_Sculk_Sensor_(N)_JE2.gif` | `calibrated_sculk_sensor` |
| `campfire.png` | 营火 | 中文 Wiki | `Campfire_JE2_BE2.gif` | `campfire` |
| `cartography_table.png` | 制图台 | 中文 Wiki | `Cartography_Table_JE3_BE2.png` | `cartography_table` |
| `cauldron.png` | 炼药锅 | 中文 Wiki | `Cauldron_JE10.png` | `cauldron` |
| `chain.png` | 铁链 | 中文 Wiki | `Iron_Chain_(UD)_JE2.png` | `chain` |
| `chest.png` | 箱子 | 中文 Wiki | `Chest_JE2_BE3.gif` | `chest` |
| `chiseled_bookshelf.png` | 雕纹书架 | 中文 Wiki | `Chiseled_Bookshelf_(S)_JE2_BE1.png` | `chiseled_bookshelf` |
| `comparator.png` | 红石比较器 | 中文 Wiki | `Redstone_Comparator_(N)_JE7.png` | `comparator`, `powered_comparator`, `unpowered_comparator` |
| `composter.png` | 堆肥桶 | 中文 Wiki | `Composter_JE1.png` | `composter` |
| `conduit.png` | 潮涌核心 | 中文 Wiki | `Conduit_JE1_BE1.png` | `conduit` |
| `copper_chest.png` | 铜箱子 | 中文 Wiki | `Copper_Chest_(S)_JE2.png` | `copper_chest` |
| `copper_golem_statue.png` | 铜傀儡像 | 中文 Wiki | `Copper_Golem_Statue_(S)_JE1.png` | `copper_golem_statue`, `exposed_copper_golem_statue`, `oxidized_copper_golem_statue`, `waxed_copper_golem_statue`, `waxed_exposed_copper_golem_statue`, `waxed_oxidized_copper_golem_statue`, `waxed_weathered_copper_golem_statue`, `weathered_copper_golem_statue` |
| `copper_lantern.png` | 铜灯笼 | 中文 Wiki | `Copper_Lantern_JE2_BE2.gif` | `copper_lantern` |
| `crafting_table.png` | 工作台 | 中文 Wiki | `Crafting_Table_JE4_BE3.png` | `crafting_table` |
| `creaking_heart.png` | 嘎枝之心 | 中文 Wiki | `Creaking_Heart_(UD)_JE2_BE2.png` | `creaking_heart` |
| `daylight_detector.png` | 阳光探测器 | 中文 Wiki | `Daylight_Detector_JE1_BE1.png` | `daylight_detector` |
| `debug_stick.png` | 调试棒 | 中文 Wiki | `Debug_Stick.gif` | `debug_stick` |
| `decorated_pot.png` | 饰纹陶罐 | 中文 Wiki | `Decorated_Pot_JE2_BE2.png` | `decorated_pot` |
| `diamond_nautilus_armor.png` | Diamond Nautilus Armor | 英文 Wiki | `Diamond_Nautilus_Armor_JE1_BE2.png` | `diamond_nautilus_armor` |
| `dispenser.png` | 发射器 | 中文 Wiki | `Dispenser_(S)_JE7_BE2.png` | `dispenser` |
| `dragon_egg.png` | 龙蛋 | 中文 Wiki | `Dragon_Egg_JE3.png` | `dragon_egg` |
| `dropper.png` | 投掷器 | 中文 Wiki | `Dropper_(S)_JE5.png` | `dropper` |
| `enchanting_table.png` | 附魔台 | 中文 Wiki | `Enchanting_Table.gif` | `enchanting_table` |
| `end_portal_frame.png` | 末地传送门框架 | 中文 Wiki | `End_Portal_Frame_JE4_BE3.png` | `end_portal_frame` |
| `ender_chest.png` | 末影箱 | 中文 Wiki | `Ender_Chest.gif` | `ender_chest` |
| `fletching_table.png` | 制箭台 | 中文 Wiki | `Fletching_Table_JE2_BE1.png` | `fletching_table` |
| `flower_pot.png` | 花盆 | 中文 Wiki | `Flower_Pot_JE2_BE2.png` | `flower_pot` |
| `furnace.png` | 熔炉 | 中文 Wiki | `Furnace_(S)_JE8.png` | `furnace`, `lit_furnace` |
| `grindstone.png` | 砂轮 | 中文 Wiki | `Grindstone_JE2_BE2.png` | `grindstone` |
| `heavy_core.png` | 沉重核心 | 中文 Wiki | `Heavy_Core_JE1_BE1.png` | `heavy_core` |
| `hopper.png` | 漏斗 | 中文 Wiki | `Hopper_JE3_BE2.png` | `hopper` |
| `iron_bars.png` | 铁栏杆 | 中文 Wiki | `Iron_Bars_(EW)_JE7.png` | `iron_bars` |
| `lantern.png` | 灯笼 | 中文 Wiki | `Lantern_JE1_BE1.gif` | `lantern` |
| `lectern.png` | 讲台 | 中文 Wiki | `Lectern_(S)_JE3.png` | `lectern` |
| `lever.png` | 拉杆 | 中文 Wiki | `Lever_JE3_BE2.png` | `lever` |
| `lightning_rod.png` | 避雷针 | 中文 Wiki | `Lightning_Rod_(U)_JE3.png` | `lightning_rod` |
| `loom.png` | 织布机 | 中文 Wiki | `Loom_(S)_JE1_BE1.png` | `loom` |
| `mob_spawner.png` | 刷怪笼 | 中文 Wiki | `Spawner_JE4.png` | `mob_spawner` |
| `observer.png` | 侦测器 | 中文 Wiki | `Observer_JE4.png` | `observer` |
| `piston.png` | 活塞 | 中文 Wiki | `Piston_(U)_JE4.png` | `piston` |
| `redstone_torch.png` | 红石火把 | 中文 Wiki | `Redstone_Torch_JE5.png` | `redstone_torch` |
| `repeater.png` | 红石中继器 | 中文 Wiki | `Redstone_Repeater_(delay_1)_(N)_JE8.png` | `powered_repeater`, `repeater`, `unpowered_repeater` |
| `respawn_anchor.png` | 重生锚 | 中文 Wiki | `Respawn_Anchor_Charges_0_JE1_BE1.png` | `respawn_anchor` |
| `sculk_sensor.png` | 幽匿感测体 | 中文 Wiki | `Inactive_Sculk_Sensor_JE1.gif` | `sculk_sensor` |
| `sculk_shrieker.png` | 幽匿尖啸体 | 中文 Wiki | `Sculk_Shrieker_JE2_BE3.gif` | `sculk_shrieker` |
| `sea_pickle.png` | 海泡菜 | 中文 Wiki | `Sea_Pickle_1_JE1_BE1.png` | `sea_pickle` |
| `shield.png` | 盾牌 | 中文 Wiki | `Shield_JE2_BE1.png` | `shield` |
| `smithing_table.png` | 锻造台 | 中文 Wiki | `Smithing_Table_JE2_BE2.png` | `smithing_table` |
| `smoker.png` | 烟熏炉 | 中文 Wiki | `Smoker_JE2_BE2.png` | `smoker` |
| `sniffer_egg.png` | 嗅探兽蛋 | 中文 Wiki | `Sniffer_Egg_Age_0_JE1_BE1.png` | `sniffer_egg` |
| `soul_campfire.png` | 灵魂营火 | 中文 Wiki | `Soul_Campfire_JE1_BE1.gif` | `soul_campfire` |
| `soul_lantern.png` | 灵魂灯笼 | 中文 Wiki | `Soul_Lantern_JE2_BE1.gif` | `soul_lantern` |
| `soul_torch.png` | 灵魂火把 | 中文 Wiki | `Soul_Torch_JE1.png` | `soul_torch` |
| `sticky_piston.png` | Sticky Piston | 英文 Wiki | `Sticky_Piston_(U)_JE3.gif` | `sticky_piston` |
| `stonecutter.png` | 切石机 | 中文 Wiki | `Stonecutter_(N)_JE3.gif` | `stonecutter` |
| `torch.png` | 火把 | 中文 Wiki | `Torch_JE4_BE2.png` | `torch` |
| `trapped_chest.png` | 陷阱箱 | 中文 Wiki | `Trapped_Chest_JE1_BE1.gif` | `trapped_chest` |
| `trial_spawner.png` | 试炼刷怪笼 | 中文 Wiki | `Trial_Spawner_(inactive)_JE4_BE3.png` | `trial_spawner` |
| `tripwire_hook.png` | 绊线钩 | 中文 Wiki | `Tripwire_Hook_(S)_JE5.png` | `tripwire_hook` |
| `turtle_egg.png` | 海龟蛋 | 中文 Wiki | `Turtle_Egg_1_JE2_BE1.png` | `turtle_egg` |
| `vault.png` | 宝库 | 中文 Wiki | `Vault_JE5_BE5.png` | `vault` |
| `wooden_spear.png` | Wooden Spear | 英文 Wiki | `Held_Wooden_Spear_JE2_BE1.png` | `wooden_spear` |

生成时间：2027-01-02
