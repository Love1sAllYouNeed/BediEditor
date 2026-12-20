# Provenance（来源与许可记录）

BediEditor 自身许可证：MIT（`LICENSE`）。

## 规则

- **不复制 AGPL 代码**：BedrockMap 与 bedrock-level 均为 AGPL-3.0。本工程只参考其
  *文档*（键格式、子区块/调色板编码说明），所有解析逻辑按文档重新实现。
- **技术方案来源**：以下项目仅作方案参考（研究后自写实现）：
  - CoralFans-Dev/CoralMap（CC0-1.0，公有领域）：DX11/DX12 Present 钩子 + ImGui
    接入、客户端区块读取、地图取色的工程验证。其代码为公有领域，但本工程仍按
    BediEditor 的结构重写，未整段拷贝。
  - amatouhake/Lamium（LGPL-3.0-only）：客户端 SDK 打包做法（官方 release zip +
    dumpbin/lib 生成导入库 + bedrockdata 头文件）与贴图平均色取色的参考；
    `xmake-repo/packages/l/levilamina-client-sdk/xmake.lua` 为本工程自写配方，功能等价；
    贴图取色/群系染色回退等实现按 Lamium 小地图的做法重新编写，未复制其代码。
  - LiteLDev/xmake-repo：`xmake-repo/` 里的通用包配方来自该仓库（各包遵循其自身许可），
    仅做了 URL 镜像（gh-proxy）与版本裁剪；`bedrockdata` 版本表按需增补。
  - LiteLDev/LeviBuildScript：通过 xmake 包正常使用（linkrule/modpacker 规则）。
  - qing85566/ChiyanMap：仅阅读，未使用。
- **数据文件**：`resource/biome_color.json` 等如采用外部数据表须注明来源与许可；
  当前版本未内置外部数据文件。

## 依赖许可摘要

| 依赖 | 许可 | 用途 |
|---|---|---|
| LeviLamina / LeviBuildScript / bedrockdata / prelink | LGPL-3.0 / LGPL-3.0 / 与上游一致 | 模组 SDK 与打包/符号解析规则 |
| imgui | MIT | 游戏内 UI |
| nlohmann_json | MIT | JSON |
| stb (stb_image) | MIT / Public Domain | 贴图 PNG 解码（地图取色） |
| 其余 C++ 依赖（entt/fmt/glm 等） | 各自开源许可 | SDK 头文件传递依赖 |

## 参考链接

- BedrockMap：https://github.com/bedrock-dev/BedrockMap （AGPL-3.0，仅参考其文档/思路，未复制代码）
- bedrock-level：https://github.com/bedrock-level/bedrock-level （AGPL-3.0，仅参考其格式文档，未复制代码）
- CoralMap：https://github.com/CoralFans-Dev/CoralMap （CC0-1.0）
- Lamium：https://github.com/amatouhake/Lamium （LGPL-3.0-only，仅参考做法）
- LeviLamina：https://github.com/LiteLDev/LeviLamina
- xmake-repo：https://github.com/LiteLDev/xmake-repo
