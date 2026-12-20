# 构建指南（Windows x64）

## 环境要求

- Windows 10 / 11 x64
- **Visual Studio 2022 Build Tools**（C++ 工作负载 + Windows SDK）——提供 `dumpbin` / `lib` 及 MSVC 头文件/运行库
- **LLVM / clang-cl**（推荐 LLVM 23；默认在 `C:\Program Files\LLVM\bin`，按实际安装路径加入 `PATH`）
- **xmake** ≥ 3.1.3
- **Git**
- 可访问 GitHub 的网络。本仓库 `xmake-repo/` 里的包下载地址带 `https://gh-proxy.com/` 镜像前缀（面向国内网络）；
  如果你所在网络访问 GitHub 正常或镜像不可用，把 `xmake-repo/` 里的 URL 前缀改回 `https://github.com/` 即可。

## 构建

在对应版本目录下执行（`BediEditor/` = Minecraft 1.26.60 主线；`26.51/` = Minecraft 1.26.51 兼容版）：

```powershell
xmake f -a x64 -m release -p windows --target_type=client -y
xmake
```

或使用脚本：`scripts\build.ps1 -Release`（等价于上面两条命令）。

产物：

- `dist/mods/BediEditor/BediEditor.dll` + `manifest.json`（部署目录：把 `BediEditor/` 整个拷进实例的 `mods/` 下）
- `bin/BediEditor/`（modpacker 输出，debug 构建时含 PDB）
- Debug 构建：`xmake f -a x64 -m debug -p windows --target_type=client -y` 后 `xmake`。

> 若 xmake 正在构建/部署时游戏还开着，复制 `dist/mods/BediEditor/BediEditor.dll` 会因文件占用失败——先关游戏再部署。

## 依赖与本地 xmake-repo

`xmake-repo/` 是本工程自带的本地包仓库（基于 LiteLDev/xmake-repo 的包配方 + 本工程自写的 `levilamina-client-sdk` 配方，
包 URL 做了 gh-proxy 镜像处理）。各版本使用的关键依赖：

| 项目目录 | Minecraft | LeviLamina Client | SDK 包 | 符号数据 | prelink |
|---|---|---|---|---|---|
| `BediEditor/` | 1.26.60.x | 26.60.x | `levilamina-client-sdk 26.60.4` | `bedrockdata v26.60.5-client.11` | 自动（随包） |
| `26.51/` | 1.26.51.x | 26.51.9 | `levilamina-client-sdk 26.51.9` | `bedrockdata v26.51.1-client.12` | `v0.8.7` |

SDK 配方流程：下载 LeviLamina 对应 tag 的源码（`mc/` 头文件）+ 官方 client release zip（运行时），
用 `dumpbin /exports` + `lib /def` 生成 `LeviLamina.lib`；`LeviBuildScript` 的 `linkrule` 再用 `prelink` +
`bedrock_runtime_data` 把游戏符号解析成 `bedrock_runtime_api.lib`，供模组链接。

首次构建会下载并缓存所需依赖包。若 xmake 全局目录受限或头文件路径过长，可设置 `XMAKE_GLOBALDIR` 到较短路径
（如 `C:\xm`），并让 `TMP`/`TEMP` 指向较短路径。

## 常见问题

- **xmake 在 PowerShell 下退出码可能不准确**（常见 `-1`）：建议用 `cmd /c "xmake -r > build.log 2>&1"` 后看日志里的 `build ok` / `error:`。
- **链接报 LNK2019（游戏符号缺失）**：确认该版本目录的 `xmake-repo/` 里 `levilamina-client-sdk` 与 `bedrockdata` 版本匹配（见上表）；
  不同 LL 版本的符号表不同，不能混用。
- **xmake 包索引报版本号解析错误**：官方 xmake-repo 偶有不合规版本号包；本仓库只保留构建所需包，若更新了全局仓库需重新清理。
- **修改世界数据**：先备份存档；群系 / HSA 写入后需退出重进（或重载区块）生效。
