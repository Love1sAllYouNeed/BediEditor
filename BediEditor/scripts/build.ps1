# BediEditor 构建脚本（Windows）
# 前置：VS Build Tools 2022（C++ 工作负载）、LLVM/clang-cl、xmake、Git 已安装并在 PATH 中
# 用法：powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Release
param(
    [switch]$Release
)

$ErrorActionPreference = 'Stop'

$project = Split-Path -Parent $PSScriptRoot
Set-Location $project

$mode = if ($Release) { 'release' } else { 'debug' }
Write-Host "== xmake f -a x64 -m $mode -p windows --target_type=client -y"
& xmake f -a x64 -m $mode -p windows --target_type=client -y
Write-Host "== xmake"
& xmake

# 说明：xmake 在 PowerShell 下的退出码可能不准确（常见 -1）；请以输出里是否出现 "build ok"
# 以及 dist/mods/BediEditor/BediEditor.dll 是否更新为准。
