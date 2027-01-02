# 实体图标覆盖报告

数据源：`zh_CN.lang`（Minecraft Bedrock 1.26.60.05 资源包）中的实体 ID 表（`GameIdTables.inc`，共 143 项）；
全身外观图来自 Minecraft Wiki（CC BY-NC-SA 3.0）与 Minecraft Bedrock 游戏自带渲染（仅 `player`）；v1.9.1 起实体列表 / 详情 / 刷怪蛋回退优先使用头像（`assets/entities/heads/`，90 条映射 / 88 张 PNG，来源见 `HEADS.md`）。

- **实体表条目**：143
- **成功配图实体**：141（`EntityImages.inc` 中 141 条映射，去重后 135 个 PNG 文件）
- **未配图实体**：2
- **头像配图**：90 / 143（`EntityHeadImages.inc` 90 条映射，去重 88 张 PNG；其余回退全身图 / 刷怪蛋）
- **图片规格**：PNG（RGBA，保留透明通道）；去除全透明边缘后，宽度缩放至 ≤200 px（高体型生物高度可超过 200 px）；GIF 取首帧、WebP 直接转 PNG。

## 未配图实体（failed / unmatched）

| 实体 ID | 中文名 | 原因 |
|---|---|---|
| `minecraft:moving_block` | 移动的方块 | Wiki 无该技术实体的独立渲染图（仅有 16×16 方块小图标，清晰度不足，未采用） |
| `minecraft:unknown` | 未知 | 占位实体（`entity.unknown.name=未知`），非真实可生成实体，无图 |

注：`entity.editor:map_marker`（地图标记）因 ID 含 `:` 非法字符，未纳入实体表。

## 共用/回退图标说明

- 为兼容 `GameAssets.cpp` 的别名表，`zombie_pigman` 的 stem 取 `zombified_piglin`，`evocation_illager` 取 `evoker`；两者仍由 `EntityImages.inc` 的表项映射，旧/新实体 ID 均可命中。
- 同物种/同图标共用一个 stem（表内多对一）：
  - `villager_v2` → `villager`；`zombie_villager_v2` → `zombie_villager`
  - `chest_raft` → `chest_boat`；`ice_ball` → `ice_bomb`
  - `breeze_wind_charge_projectile` / `wind_charge_projectile` → `wind_charge`
  - `wither_skull_dangerous` → `wither_skull`
- 部分弹射物/技术实体使用 Wiki 对应文件或同类渲染：
  - `small_fireball` 使用 Wiki `Fireball` 火焰弹精灵（与 `fireball` 同图）；
  - `dragon_fireball` 使用 `File:Dragon Fireball BE2.png`；
  - `evocation_fang` 使用 `File:Evoker Fangs JE2 BE2.png`；`shulker_bullet` 使用 `File:Shulker Bullet.png`；`wither_skull` 使用 `File:Wither Skull JE2 BE2.png`；
  - `elder_guardian_ghost` 使用 `File:Elder Guardian Ghost BE1.png`；`xp_orb` 使用 `File:Experience Orb.gif`（首帧）；
  - `lightning_bolt` 使用 `File:Lightning Bolt.png`（透明闪电渲染）；`area_effect_cloud` 使用 `File:Area Effect Cloud.png`；
  - `lingering_potion` 为 Wiki `Lingering Potion` 页首图（滞留水瓶精灵）；`tripod_camera` 使用 `Camera` 页渲染；`npc` 使用 `File:NPC.png`。

## 全部已配图实体

| 实体 ID | 中文名 | stem | 来源 |
|---|---|---|---|
| `minecraft:agent` | 智能体 | `agent.png` | Minecraft Wiki — Agent |
| `minecraft:allay` | 悦灵 | `allay.png` | Minecraft Wiki — Allay |
| `minecraft:area_effect_cloud` | 区域效果云 | `area_effect_cloud.png` | Minecraft Wiki — File:Area Effect Cloud.png |
| `minecraft:armadillo` | 犰狳 | `armadillo.png` | Minecraft Wiki — Armadillo |
| `minecraft:armor_stand` | 盔甲架 | `armor_stand.png` | Minecraft Wiki — Armor Stand |
| `minecraft:arrow` | 箭 | `arrow.png` | Minecraft Wiki — Arrow |
| `minecraft:axolotl` | 美西螈 | `axolotl.png` | Minecraft Wiki — Axolotl |
| `minecraft:balloon` | 气球 | `balloon.png` | Minecraft Wiki — Balloon |
| `minecraft:bat` | 蝙蝠 | `bat.png` | Minecraft Wiki — Bat |
| `minecraft:bee` | 蜜蜂 | `bee.png` | Minecraft Wiki — Bee |
| `minecraft:blaze` | 烈焰人 | `blaze.png` | Minecraft Wiki — Blaze |
| `minecraft:boat` | 船 | `boat.png` | Minecraft Wiki — Boat |
| `minecraft:bogged` | 沼骸 | `bogged.png` | Minecraft Wiki — Bogged |
| `minecraft:breeze` | 旋风人 | `breeze.png` | Minecraft Wiki — Breeze |
| `minecraft:breeze_wind_charge_projectile` | 风弹 | `wind_charge.png` | Minecraft Wiki — Wind Charge |
| `minecraft:camel` | 骆驼 | `camel.png` | Minecraft Wiki — Camel |
| `minecraft:camel_husk` | 骆驼尸壳 | `camel_husk.png` | Minecraft Wiki — Camel Husk |
| `minecraft:cat` | 猫 | `cat.png` | Minecraft Wiki — Cat |
| `minecraft:cave_spider` | 洞穴蜘蛛 | `cave_spider.png` | Minecraft Wiki — Cave Spider |
| `minecraft:chest_boat` | 运输船 | `chest_boat.png` | Minecraft Wiki — Boat with Chest |
| `minecraft:chest_minecart` | 运输矿车 | `chest_minecart.png` | Minecraft Wiki — Minecart with Chest |
| `minecraft:chest_raft` | 运输竹筏 | `chest_boat.png` | Minecraft Wiki — Boat with Chest |
| `minecraft:chicken` | 鸡 | `chicken.png` | Minecraft Wiki — Chicken |
| `minecraft:cod` | 鳕鱼 | `cod.png` | Minecraft Wiki — Cod |
| `minecraft:command_block_minecart` | 命令方块矿车 | `command_block_minecart.png` | Minecraft Wiki — Minecart with Command Block |
| `minecraft:copper_golem` | 铜傀儡 | `copper_golem.png` | Minecraft Wiki — Copper Golem |
| `minecraft:cow` | 牛 | `cow.png` | Minecraft Wiki — Cow |
| `minecraft:creaking` | 嘎枝 | `creaking.png` | Minecraft Wiki — Creaking |
| `minecraft:creeper` | 苦力怕 | `creeper.png` | Minecraft Wiki — Creeper |
| `minecraft:cushion` | 坐垫 | `cushion.png` | Minecraft Wiki — Cushion |
| `minecraft:dolphin` | 海豚 | `dolphin.png` | Minecraft Wiki — Dolphin |
| `minecraft:donkey` | 驴 | `donkey.png` | Minecraft Wiki — Donkey |
| `minecraft:dragon_fireball` | 末影龙火球 | `dragon_fireball.png` | Minecraft Wiki — File:Dragon Fireball BE2.png |
| `minecraft:drowned` | 溺尸 | `drowned.png` | Minecraft Wiki — Drowned |
| `minecraft:egg` | 掷出的鸡蛋 | `egg.png` | Minecraft Wiki — Egg |
| `minecraft:elder_guardian` | 远古守卫者 | `elder_guardian.png` | Minecraft Wiki — Elder Guardian |
| `minecraft:elder_guardian_ghost` | 远古守卫者幽灵 | `elder_guardian_ghost.png` | Minecraft Wiki — File:Elder Guardian Ghost BE1.png |
| `minecraft:ender_crystal` | 末地水晶 | `ender_crystal.png` | Minecraft Wiki — End Crystal |
| `minecraft:ender_dragon` | 末影龙 | `ender_dragon.png` | Minecraft Wiki — Ender Dragon |
| `minecraft:ender_pearl` | 掷出的末影珍珠 | `ender_pearl.png` | Minecraft Wiki — Ender Pearl |
| `minecraft:enderman` | 末影人 | `enderman.png` | Minecraft Wiki — Enderman |
| `minecraft:endermite` | 末影螨 | `endermite.png` | Minecraft Wiki — Endermite |
| `minecraft:evocation_fang` | 唤魔者尖牙 | `evocation_fang.png` | Minecraft Wiki — File:Evoker Fangs JE2 BE2.png |
| `minecraft:evocation_illager` | 唤魔者 | `evoker.png` | Minecraft Wiki — Evoker |
| `minecraft:eye_of_ender_signal` | 末影之眼 | `eye_of_ender_signal.png` | Minecraft Wiki — Eye of Ender |
| `minecraft:falling_block` | 下落的方块 | `falling_block.png` | Minecraft Wiki — Falling Block |
| `minecraft:fireball` | 火球 | `fireball.png` | Minecraft Wiki — Fireball |
| `minecraft:fireworks_rocket` | 烟花火箭 | `fireworks_rocket.png` | Minecraft Wiki — Firework Rocket |
| `minecraft:fishing_hook` | 浮漂 | `fishing_hook.png` | Minecraft Wiki — Fishing Rod |
| `minecraft:fox` | 狐狸 | `fox.png` | Minecraft Wiki — Fox |
| `minecraft:frog` | 青蛙 | `frog.png` | Minecraft Wiki — Frog |
| `minecraft:frostbite` | 冻尸 | `frostbite.png` | Minecraft Wiki — Frostbite |
| `minecraft:furnace_minecart` | 动力矿车 | `furnace_minecart.png` | Minecraft Wiki — Minecart with Furnace |
| `minecraft:ghast` | 恶魂 | `ghast.png` | Minecraft Wiki — Ghast |
| `minecraft:glow_squid` | 发光鱿鱼 | `glow_squid.png` | Minecraft Wiki — Glow Squid |
| `minecraft:goat` | 山羊 | `goat.png` | Minecraft Wiki — Goat |
| `minecraft:guardian` | 守卫者 | `guardian.png` | Minecraft Wiki — Guardian |
| `minecraft:happy_ghast` | 快乐恶魂 | `happy_ghast.png` | Minecraft Wiki — Happy Ghast |
| `minecraft:hoglin` | 疣猪兽 | `hoglin.png` | Minecraft Wiki — Hoglin |
| `minecraft:hopper_minecart` | 漏斗矿车 | `hopper_minecart.png` | Minecraft Wiki — Minecart with Hopper |
| `minecraft:horse` | 马 | `horse.png` | Minecraft Wiki — Horse |
| `minecraft:husk` | 尸壳 | `husk.png` | Minecraft Wiki — Husk |
| `minecraft:ice_ball` | 冰球 | `ice_bomb.png` | Minecraft Wiki — Ice Bomb |
| `minecraft:ice_bomb` | 冰弹 | `ice_bomb.png` | Minecraft Wiki — Ice Bomb |
| `minecraft:iron_golem` | 铁傀儡 | `iron_golem.png` | Minecraft Wiki — Iron Golem |
| `minecraft:item` | 物品 | `item.png` | Minecraft Wiki — Item (entity) |
| `minecraft:leash_knot` | 拴绳结 | `leash_knot.png` | Minecraft Wiki — Lead |
| `minecraft:lightning_bolt` | 闪电束 | `lightning_bolt.png` | Minecraft Wiki — File:Lightning Bolt.png |
| `minecraft:lingering_potion` | 滞留药水 | `lingering_potion.png` | Minecraft Wiki — Lingering Potion |
| `minecraft:llama` | 羊驼 | `llama.png` | Minecraft Wiki — Llama |
| `minecraft:llama_spit` | 羊驼唾沫 | `llama_spit.png` | Minecraft Wiki — Llama Spit |
| `minecraft:magma_cube` | 岩浆怪 | `magma_cube.png` | Minecraft Wiki — Magma Cube |
| `minecraft:minecart` | 矿车 | `minecart.png` | Minecraft Wiki — Minecart |
| `minecraft:mooshroom` | 哞菇 | `mooshroom.png` | Minecraft Wiki — Mooshroom |
| `minecraft:mule` | 骡 | `mule.png` | Minecraft Wiki — Mule |
| `minecraft:nautilus` | 鹦鹉螺 | `nautilus.png` | Minecraft Wiki — Nautilus |
| `minecraft:npc` | 非玩家角色 | `npc.png` | Minecraft Wiki — File:NPC.png |
| `minecraft:ocelot` | 豹猫 | `ocelot.png` | Minecraft Wiki — Ocelot |
| `minecraft:ominous_item_spawner` | 不祥之物生成器 | `ominous_item_spawner.png` | Minecraft Wiki — Ominous Item Spawner |
| `minecraft:painting` | 画 | `painting.png` | Minecraft Wiki — Painting |
| `minecraft:panda` | 熊猫 | `panda.png` | Minecraft Wiki — Panda |
| `minecraft:parched` | 焦骸 | `parched.png` | Minecraft Wiki — Parched |
| `minecraft:parrot` | 鹦鹉 | `parrot.png` | Minecraft Wiki — Parrot |
| `minecraft:phantom` | 幻翼 | `phantom.png` | Minecraft Wiki — Phantom |
| `minecraft:pig` | 猪 | `pig.png` | Minecraft Wiki — Pig |
| `minecraft:piglin` | 猪灵 | `piglin.png` | Minecraft Wiki — Piglin |
| `minecraft:piglin_brute` | 猪灵蛮兵 | `piglin_brute.png` | Minecraft Wiki — Piglin Brute |
| `minecraft:pillager` | 掠夺者 | `pillager.png` | Minecraft Wiki — Pillager |
| `minecraft:player` | 玩家 | `player.png` | 游戏素材 `minecraftpe/images/steve_forward.png` |
| `minecraft:polar_bear` | 北极熊 | `polar_bear.png` | Minecraft Wiki — Polar Bear |
| `minecraft:pufferfish` | 河豚 | `pufferfish.png` | Minecraft Wiki — Pufferfish |
| `minecraft:rabbit` | 兔子 | `rabbit.png` | Minecraft Wiki — Rabbit |
| `minecraft:ravager` | 劫掠兽 | `ravager.png` | Minecraft Wiki — Ravager |
| `minecraft:salmon` | 鲑鱼 | `salmon.png` | Minecraft Wiki — Salmon |
| `minecraft:sheep` | 绵羊 | `sheep.png` | Minecraft Wiki — Sheep |
| `minecraft:shulker` | 潜影贝 | `shulker.png` | Minecraft Wiki — Shulker |
| `minecraft:shulker_bullet` | 潜影弹 | `shulker_bullet.png` | Minecraft Wiki — File:Shulker Bullet.png |
| `minecraft:silverfish` | 蠹虫 | `silverfish.png` | Minecraft Wiki — Silverfish |
| `minecraft:skeleton` | 骷髅 | `skeleton.png` | Minecraft Wiki — Skeleton |
| `minecraft:skeleton_horse` | 骷髅马 | `skeleton_horse.png` | Minecraft Wiki — Skeleton Horse |
| `minecraft:slime` | 史莱姆 | `slime.png` | Minecraft Wiki — Slime |
| `minecraft:small_fireball` | 小火球 | `small_fireball.png` | Minecraft Wiki — Small Fireball |
| `minecraft:sniffer` | 嗅探兽 | `sniffer.png` | Minecraft Wiki — Sniffer |
| `minecraft:snow_golem` | 雪傀儡 | `snow_golem.png` | Minecraft Wiki — Snow Golem |
| `minecraft:snowball` | 雪球 | `snowball.png` | Minecraft Wiki — Snowball |
| `minecraft:spider` | 蜘蛛 | `spider.png` | Minecraft Wiki — Spider |
| `minecraft:splash_potion` | 药水 | `splash_potion.png` | Minecraft Wiki — Splash Potion |
| `minecraft:squid` | 鱿鱼 | `squid.png` | Minecraft Wiki — Squid |
| `minecraft:stray` | 流浪者 | `stray.png` | Minecraft Wiki — Stray |
| `minecraft:strider` | 炽足兽 | `strider.png` | Minecraft Wiki — Strider |
| `minecraft:sulfur_cube` | 硫方怪 | `sulfur_cube.png` | Minecraft Wiki — Sulfur Cube |
| `minecraft:tadpole` | 蝌蚪 | `tadpole.png` | Minecraft Wiki — Tadpole |
| `minecraft:thrown_trident` | 三叉戟 | `thrown_trident.png` | Minecraft Wiki — Trident |
| `minecraft:tnt` | 被激活的TNT | `tnt.png` | Minecraft Wiki — TNT |
| `minecraft:tnt_minecart` | TNT矿车 | `tnt_minecart.png` | Minecraft Wiki — Minecart with TNT |
| `minecraft:trader_llama` | 行商羊驼 | `trader_llama.png` | Minecraft Wiki — Trader Llama |
| `minecraft:tripod_camera` | 摄像机 | `tripod_camera.png` | Minecraft Wiki — Camera |
| `minecraft:tropicalfish` | 热带鱼 | `tropicalfish.png` | Minecraft Wiki — Tropical Fish |
| `minecraft:turtle` | 海龟 | `turtle.png` | Minecraft Wiki — Turtle |
| `minecraft:vex` | 恼鬼 | `vex.png` | Minecraft Wiki — Vex |
| `minecraft:villager` | 村民 | `villager.png` | Minecraft Wiki — Villager |
| `minecraft:villager_v2` | 村民 | `villager.png` | Minecraft Wiki — Villager |
| `minecraft:vindicator` | 卫道士 | `vindicator.png` | Minecraft Wiki — Vindicator |
| `minecraft:wandering_trader` | 流浪商人 | `wandering_trader.png` | Minecraft Wiki — Wandering Trader |
| `minecraft:warden` | 监守者 | `warden.png` | Minecraft Wiki — Warden |
| `minecraft:wind_charge_projectile` | 风弹 | `wind_charge.png` | Minecraft Wiki — Wind Charge |
| `minecraft:witch` | 女巫 | `witch.png` | Minecraft Wiki — Witch |
| `minecraft:wither` | 凋灵 | `wither.png` | Minecraft Wiki — Wither |
| `minecraft:wither_skeleton` | 凋灵骷髅 | `wither_skeleton.png` | Minecraft Wiki — Wither Skeleton |
| `minecraft:wither_skull` | 凋灵之首 | `wither_skull.png` | Minecraft Wiki — File:Wither Skull JE2 BE2.png |
| `minecraft:wither_skull_dangerous` | 凋灵之首 | `wither_skull.png` | Minecraft Wiki — File:Wither Skull JE2 BE2.png |
| `minecraft:wolf` | 狼 | `wolf.png` | Minecraft Wiki — Wolf |
| `minecraft:xp_bottle` | 掷出的附魔之瓶 | `xp_bottle.png` | Minecraft Wiki — Bottle o' Enchanting |
| `minecraft:xp_orb` | 经验球 | `xp_orb.png` | Minecraft Wiki — File:Experience Orb.gif |
| `minecraft:zoglin` | 僵尸疣猪兽 | `zoglin.png` | Minecraft Wiki — Zoglin |
| `minecraft:zombie` | 僵尸 | `zombie.png` | Minecraft Wiki — Zombie |
| `minecraft:zombie_horse` | 僵尸马 | `zombie_horse.png` | Minecraft Wiki — Zombie Horse |
| `minecraft:zombie_nautilus` | 僵尸鹦鹉螺 | `zombie_nautilus.png` | Minecraft Wiki — Zombie Nautilus |
| `minecraft:zombie_pigman` | 僵尸猪灵 | `zombified_piglin.png` | Minecraft Wiki — Zombified Piglin |
| `minecraft:zombie_villager` | 僵尸村民 | `zombie_villager.png` | Minecraft Wiki — Zombie Villager |
| `minecraft:zombie_villager_v2` | 僵尸村民 | `zombie_villager.png` | Minecraft Wiki — Zombie Villager |

生成时间：2027-01-01 23:39 (Asia/Shanghai)
生成脚本未纳入仓库（仅产出静态资源）；如重跑，请保留本目录 PNG 缓存。
